#include "TunerWeaponPlan.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TunerDamageModel.h"
#include "TunerGrounding.h"
#include "TunerRecoilSim.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerWeapon, Log, All);

namespace LyraTunerWeaponPlanImpl
{
	const TArray<FTunerWeaponCopyTable>& CopyTables()
	{
		static const TArray<FTunerWeaponCopyTable> Tables = []()
		{
			TArray<FTunerWeaponCopyTable> Out;

			// 권총: S1 스파이크로 확정(내부 조사 노트 "무기 복제"). 수치를 가진 사슬 6개만 복제한다.
			FTunerWeaponCopyTable& Pistol = Out.AddDefaulted_GetRef();
			Pistol.BaseWeapon = TEXT("Pistol");
			Pistol.Copies =
			{
				{ TEXT("ItemDefinition"), TEXT("/ShooterCore/Weapons/Pistol/ID_Pistol") },
				{ TEXT("EquipmentDefinition"), TEXT("/ShooterCore/Weapons/Pistol/WID_Pistol") },
				{ TEXT("WeaponInstance"), TEXT("/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol") },
				{ TEXT("AbilitySet"), TEXT("/ShooterCore/Weapons/Pistol/AbilitySet_ShooterPistol") },
				{ TEXT("FireAbility"), TEXT("/ShooterCore/Weapons/Pistol/GA_Weapon_Fire_Pistol") },
				{ TEXT("DamageEffect"), TEXT("/Game/Weapons/Pistol/GE_Damage_Pistol") },
			};
			// 권총 GA는 GE_Damage를 부모 GA_Weapon_Fire 기본값에서 상속한다 -> 사본 GA CDO에 사본 GE를 설정.
			Pistol.InheritedRewires = { { TEXT("FireAbility"), TEXT("GE_Damage"), TEXT("DamageEffect") } };
			// 수치 사슬(검증기 규칙 (3)). 프로퍼티 이름: LyraInventoryItemDefinition.h:43, InventoryFragment_EquippableItem.h:20,
			// LyraEquipmentDefinition.h:47·51, LyraAbilitySet.h:34·140, GE_Damage는 부모 BP GA_Weapon_Fire 변수.
			Pistol.Chain =
			{
				{ TEXT("ItemDefinition"), TEXT("Fragments[*].EquipmentDefinition"), TEXT("EquipmentDefinition") },
				{ TEXT("EquipmentDefinition"), TEXT("InstanceType"), TEXT("WeaponInstance") },
				{ TEXT("EquipmentDefinition"), TEXT("AbilitySetsToGrant[*]"), TEXT("AbilitySet") },
				{ TEXT("AbilitySet"), TEXT("GrantedGameplayAbilities[*].Ability"), TEXT("FireAbility") },
				{ TEXT("FireAbility"), TEXT("GE_Damage"), TEXT("DamageEffect") },
			};
			// 외형 사슬(S6.5, 내부 조사 노트 "무기 외형 복제"): WID ActorsToSpawn -> B_Pistol -> (부모 B_Weapon의 상속 메시 컴포넌트) SK_Pistol -> MI.
			// 스켈레톤·피직스 에셋·ABP·텍스처·M_Weapon은 공유.
			Pistol.AppearanceCopies =
			{
				{ TEXT("WeaponActor"), TEXT("/ShooterCore/Weapons/Pistol/B_Pistol") },
				{ TEXT("Mesh"), TEXT("/Game/Weapons/Pistol/Mesh/SK_Pistol") },
				{ TEXT("Material"), TEXT("/Game/Weapons/Pistol/Materials/MI_Weapon_Pistol") },
			};
			// 프로퍼티 이름: LyraEquipmentDefinition.h:22·55.
			Pistol.AppearanceChain =
			{
				{ TEXT("EquipmentDefinition"), TEXT("ActorsToSpawn[*].ActorToSpawn"), TEXT("WeaponActor") },
				{ TEXT("WeaponActor"), TEXT("@SkeletalMeshTemplates"), TEXT("Mesh") },
				{ TEXT("Mesh"), TEXT("@Materials"), TEXT("Material") },
			};
			Pistol.TintParameter = TEXT("Team.WeaponTint");
			// 전투 프로필(v0.7 S6, 레시피 Combat이 있을 때만): S2에서 만든 CP_Pistol. 사본 이름은 CP_<Id>.
			Pistol.CombatCopies = { { LyraTuner::Weapon::CombatProfileRole, TEXT("/LyraTuner/Combat/CP_Pistol") } };

			return Out;
		}();
		return Tables;
	}

	/** 지금 알려진 무기 Id(시뮬레이터 무기 + 레지스트리 스탯 접두사). 새 Id가 겹치면 안 된다. */
	TSet<FString> KnownWeaponIds()
	{
		TSet<FString> Ids;
		for (const FName Weapon : LyraTuner::Spread::GetSupportedWeapons())
		{
			Ids.Add(Weapon.ToString());
		}
		for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
		{
			FString Prefix;
			FString Rest;
			if (Desc.StatId.ToString().Split(TEXT("."), &Prefix, &Rest))
			{
				Ids.Add(Prefix);
			}
		}
		for (const FTunerWeaponCopyTable& Table : CopyTables())
		{
			Ids.Add(Table.BaseWeapon.ToString());
		}
		return Ids;
	}

	bool DefaultFolderExists(const FString& PackageFolder)
	{
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		if (Registry.HasAssets(FName(*PackageFolder), true))
		{
			return true;
		}
		FString Filename;
		if (FPackageName::TryConvertLongPackageNameToFilename(PackageFolder, Filename))
		{
			return IFileManager::Get().DirectoryExists(*Filename);
		}
		return false;
	}

	/** "/A/B/Name.Name_C" -> 사본 패키지 기준 경로. 오브젝트 이름의 원본 에셋 이름을 사본 이름으로 바꾼다. */
	FString RemapObjectPath(const FString& ObjectPath, const FString& SourcePackage, const FString& DestPackage)
	{
		FString PackagePart;
		FString ObjectPart;
		if (!ObjectPath.Split(TEXT("."), &PackagePart, &ObjectPart))
		{
			return DestPackage;
		}
		const FString SourceName = FPackageName::GetShortName(SourcePackage);
		const FString DestName = FPackageName::GetShortName(DestPackage);
		if (ObjectPart.StartsWith(SourceName, ESearchCase::CaseSensitive))
		{
			ObjectPart = DestName + ObjectPart.RightChop(SourceName.Len());
		}
		return DestPackage + TEXT(".") + ObjectPart;
	}

	FTunerWeaponSimSummary Summarize(const FTunerSpreadSimResult& Result)
	{
		FTunerWeaponSimSummary S;
		if (Result.Shots.Num() > 0)
		{
			S.FirstShotDeg = Result.Shots[0].FinalSpreadAngle;
			S.LastShotDeg = Result.Shots.Last().FinalSpreadAngle;
			for (const FTunerShotSample& Shot : Result.Shots)
			{
				S.MaxShotDeg = FMath::Max(S.MaxShotDeg, Shot.FinalSpreadAngle);
				S.MeanShotDeg += Shot.FinalSpreadAngle;
			}
			S.MeanShotDeg /= Result.Shots.Num();
		}
		S.RecoveryTimeSecs = Result.RecoveryTimeSecs;
		return S;
	}

	FTunerWeaponKillSummary SummarizeKill(const FTunerDamageParams& Params)
	{
		FTunerKillScenario Body;
		FTunerKillScenario Weak;
		Weak.bWeakSpot = true;
		const FTunerKillResult BodyResult = LyraTuner::Damage::ComputeShotsToKill(Params, Body);
		FTunerWeaponKillSummary K;
		K.DamagePerShotBody = BodyResult.DamagePerShot;
		K.ShotsToKillBody = BodyResult.ShotsToKill;
		K.ShotsToKillWeakSpot = LyraTuner::Damage::ComputeShotsToKill(Params, Weak).ShotsToKill;
		return K;
	}

	FTunerWeaponCombatSummary SummarizeCombat(const FTunerRecoilSimResult& Result, int32 BurstCount)
	{
		FTunerWeaponCombatSummary C;
		C.VerticalAccumDeg = Result.Shots.Num() > 0 ? Result.Shots.Last().AccumPitch : 0.0;
		C.RecoveryTimeSecs = Result.RecoveryTimeSecs;
		C.BurstCount = BurstCount;
		C.BurstCycleTimeSecs = Result.BurstCycleTimeSecs;
		return C;
	}

	/** 미리보기 반동 시뮬 발 수(10발 누적 수직, S3 지표와 같은 기준). */
	constexpr int32 CombatPreviewShots = 10;

	FString BuildMarkdown(const FTunerWeaponPlan& Plan, bool bHasSpread, bool bHasKill)
	{
		FString Md = FString::Printf(TEXT("## 무기 생성 계획: %s (기반 %s)\n\n폴더: `%s`\n\n"),
			*Plan.Recipe.NewWeaponId, *Plan.Recipe.BaseWeapon.ToString(), *Plan.DestFolder);

		Md += TEXT("### 복제\n| 역할 | 원본 | 사본 |\n|---|---|---|\n");
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			Md += FString::Printf(TEXT("| %s | `%s` | `%s` |\n"), *Copy.Role.ToString(), *Copy.SourcePackage, *Copy.DestPackage);
		}

		if (Plan.bCopyAppearance)
		{
			const FColor Srgb = Plan.TintColor.ToFColorSRGB();
			Md += FString::Printf(TEXT("\n외형: 복제(B_ 액터·SK 메시·MI), MI `%s` = #%02X%02X%02X\n"),
				*Plan.TintParameter.ToString(), Srgb.R, Srgb.G, Srgb.B);
		}
		else
		{
			Md += TEXT("\n외형: 기반 무기와 공유(레시피 Tint 없음)\n");
		}

		Md += TEXT("\n### 교체될 참조\n");
		for (const FTunerWeaponRef& Ref : Plan.Rewires)
		{
			Md += FString::Printf(TEXT("- `%s` -> `%s` (원본 `%s`)%s\n"), *Ref.Referencer, *Ref.NewTarget, *Ref.OriginalTarget,
				Ref.bInherited ? *FString::Printf(TEXT(" - 상속 참조, 생성 후 CDO `%s` 명시 설정"), *Ref.PropertyName.ToString()) : TEXT(""));
		}

		Md += TEXT("\n### 공유(원본 참조 유지)\n");
		for (const FTunerWeaponRef& Ref : Plan.Shared)
		{
			Md += FString::Printf(TEXT("- `%s` -> `%s`\n"), *Ref.Referencer, *Ref.OriginalTarget);
		}

		Md += TEXT("\n### 수치\n");
		if (Plan.StatChanges.IsEmpty())
		{
			Md += TEXT("변경 없음(기반 무기와 같은 수치).\n");
		}
		else
		{
			Md += TEXT("| 스탯 | 기반 값 | 새 값 |\n|---|---|---|\n");
			for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
			{
				Md += FString::Printf(TEXT("| %s (기반 %s) | %g | %g |\n"),
					*Change.NewStatId.ToString(), *Change.BaseStatId.ToString(), Change.OldValue, Change.NewValue);
			}
		}

		if (bHasSpread)
		{
			Md += FString::Printf(TEXT("\n### 탄퍼짐 시뮬(조준·정지 10발)\n| | 기반 | 새 무기 |\n|---|---|---|\n")
				TEXT("| 1발째(°) | %.3f | %.3f |\n| 10발째(°) | %.3f | %.3f |\n| 최대(°) | %.3f | %.3f |\n| 평균(°) | %.3f | %.3f |\n| 회복(s) | %.2f | %.2f |\n"),
				Plan.SpreadBefore.FirstShotDeg, Plan.SpreadAfter.FirstShotDeg, Plan.SpreadBefore.LastShotDeg, Plan.SpreadAfter.LastShotDeg,
				Plan.SpreadBefore.MaxShotDeg, Plan.SpreadAfter.MaxShotDeg,
				Plan.SpreadBefore.MeanShotDeg, Plan.SpreadAfter.MeanShotDeg, Plan.SpreadBefore.RecoveryTimeSecs, Plan.SpreadAfter.RecoveryTimeSecs);
		}
		if (bHasKill)
		{
			Md += FString::Printf(TEXT("\n### 처치 발 수(체력 100, 20m, 모두 명중)\n| | 기반 | 새 무기 |\n|---|---|---|\n")
				TEXT("| 한 발(몸통) | %.2f | %.2f |\n| 몸통 | %d | %d |\n| 약점 | %d | %d |\n"),
				Plan.KillBefore.DamagePerShotBody, Plan.KillAfter.DamagePerShotBody, Plan.KillBefore.ShotsToKillBody, Plan.KillAfter.ShotsToKillBody,
				Plan.KillBefore.ShotsToKillWeakSpot, Plan.KillAfter.ShotsToKillWeakSpot);
		}

		if (Plan.bCopyCombat)
		{
			Md += FString::Printf(TEXT("\n### 전투 프로필(반동·점사)\n복제 후 사본 `WeaponInstanceClass` = `%s` 명시 설정(검증기 규칙 7)\n\n")
				TEXT("| | 기반 | 새 무기 |\n|---|---|---|\n| 10발 누적 수직 반동(°) | %.3f | %.3f |\n| 반동 회복(s) | %.2f | %.2f |\n")
				TEXT("| 점사 발 수(0 = 끔) | %d | %d |\n| 점사 1회(s) | %s | %s |\n"),
				*Plan.CombatInstanceClassPath, Plan.CombatBefore.VerticalAccumDeg, Plan.CombatAfter.VerticalAccumDeg,
				Plan.CombatBefore.RecoveryTimeSecs, Plan.CombatAfter.RecoveryTimeSecs, Plan.CombatBefore.BurstCount, Plan.CombatAfter.BurstCount,
				Plan.CombatBefore.BurstCycleTimeSecs < 0.0 ? TEXT("-") : *FString::Printf(TEXT("%.3f"), Plan.CombatBefore.BurstCycleTimeSecs),
				Plan.CombatAfter.BurstCycleTimeSecs < 0.0 ? TEXT("-") : *FString::Printf(TEXT("%.3f"), Plan.CombatAfter.BurstCycleTimeSecs));
		}
		else
		{
			Md += TEXT("\n전투 프로필: 없음(레시피 Combat 비어 있음, 반동·점사 없음)\n");
		}

		if (Plan.Sources.IsEmpty())
		{
			Md += TEXT("\n근거: 기획자 지정(근거 문서 없음)\n");
		}
		else
		{
			Md += TEXT("\n근거:\n");
			for (const FTunerSourceRef& Source : Plan.Sources)
			{
				Md += FString::Printf(TEXT("- `%s` %s %s\n"), *Source.Id, *Source.DocTitle, *Source.Heading);
			}
		}
		if (!Plan.Recipe.Reason.IsEmpty())
		{
			Md += FString::Printf(TEXT("이유: %s\n"), *Plan.Recipe.Reason);
		}
		return Md;
	}

	TMap<FGuid, FTunerWeaponPlan>& PlanStore()
	{
		static TMap<FGuid, FTunerWeaponPlan> Store;
		return Store;
	}
}

TArray<FName> LyraTuner::Weapon::GetSupportedBaseWeapons()
{
	TArray<FName> Out;
	for (const FTunerWeaponCopyTable& Table : LyraTunerWeaponPlanImpl::CopyTables())
	{
		Out.Add(Table.BaseWeapon);
	}
	return Out;
}

const FTunerWeaponCopyTable* LyraTuner::Weapon::FindCopyTable(FName BaseWeapon)
{
	return LyraTunerWeaponPlanImpl::CopyTables().FindByPredicate(
		[BaseWeapon](const FTunerWeaponCopyTable& Table) { return Table.BaseWeapon == BaseWeapon; });
}

TValueOrError<void, FString> LyraTuner::Weapon::CheckWeaponId(const FString& NewWeaponId)
{
	TValueOrError<void, FString> Format = CheckWeaponIdFormat(NewWeaponId);
	if (Format.HasError())
	{
		return Format;
	}
	for (const FString& Known : LyraTunerWeaponPlanImpl::KnownWeaponIds())
	{
		if (Known.Equals(NewWeaponId, ESearchCase::IgnoreCase))
		{
			return MakeError(FString::Printf(TEXT("Invalid weapon id '%s': same as existing weapon %s"), *NewWeaponId, *Known));
		}
	}
	return MakeValue();
}

TValueOrError<void, FString> LyraTuner::Weapon::CheckWeaponIdFormat(const FString& NewWeaponId)
{
	const int32 Len = NewWeaponId.Len();
	if (Len < 2 || Len > 32)
	{
		return MakeError(FString::Printf(TEXT("Invalid weapon id '%s': length must be 2-32"), *NewWeaponId));
	}
	if (!FChar::IsAlpha(NewWeaponId[0]) || NewWeaponId[0] > 0x7f)
	{
		return MakeError(FString::Printf(TEXT("Invalid weapon id '%s': must start with an ASCII letter"), *NewWeaponId));
	}
	for (const TCHAR C : NewWeaponId)
	{
		const bool bAsciiAlnum = (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9');
		if (!bAsciiAlnum)
		{
			return MakeError(FString::Printf(TEXT("Invalid weapon id '%s': only ASCII letters and digits"), *NewWeaponId));
		}
	}
	return MakeValue();
}

TValueOrError<FString, FString> LyraTuner::Weapon::MakeDestPackageName(const FString& SourcePackage, FName BaseWeapon,
	const FString& NewWeaponId, const FString& DestFolder)
{
	const FString SourceName = FPackageName::GetShortName(SourcePackage);
	const FString Base = BaseWeapon.ToString();
	if (!SourceName.Contains(Base, ESearchCase::CaseSensitive))
	{
		return MakeError(FString::Printf(TEXT("Asset name '%s' does not contain base weapon name '%s'"), *SourceName, *Base));
	}
	return MakeValue(FString::Printf(TEXT("%s/%s"), *DestFolder,
		*SourceName.Replace(*Base, *NewWeaponId, ESearchCase::CaseSensitive)));
}

TValueOrError<TOptional<FLinearColor>, FString> LyraTuner::Weapon::ParseTint(const FString& Tint)
{
	if (Tint.IsEmpty())
	{
		return MakeValue(TOptional<FLinearColor>());
	}
	bool bValid = Tint.Len() == 7 && Tint[0] == TEXT('#');
	for (int32 i = 1; bValid && i < Tint.Len(); ++i)
	{
		bValid = FChar::IsHexDigit(Tint[i]);
	}
	if (!bValid)
	{
		return MakeError(FString::Printf(TEXT("Invalid tint '%s': use \"\" (share base appearance) or \"#RRGGBB\""), *Tint));
	}
	// FColor는 sRGB, FLinearColor(FColor)가 선형으로 바꾼다(머티리얼 벡터 파라미터는 선형 값).
	return MakeValue(TOptional<FLinearColor>(FLinearColor(FColor::FromHex(Tint))));
}

TValueOrError<FTunerWeaponPlan, FString> LyraTuner::Weapon::PlanWeapon(const FTunerWeaponRecipe& Recipe)
{
	return PlanWeapon(Recipe, FTunerWeaponPlanEnv());
}

TValueOrError<FTunerWeaponPlan, FString> LyraTuner::Weapon::PlanWeapon(const FTunerWeaponRecipe& Recipe, const FTunerWeaponPlanEnv& Env)
{
	using namespace LyraTunerWeaponPlanImpl;

	// 1. 기반 무기
	const FTunerWeaponCopyTable* Table = FindCopyTable(Recipe.BaseWeapon);
	if (!Table)
	{
		TArray<FString> Names;
		for (const FName Name : GetSupportedBaseWeapons())
		{
			Names.Add(Name.ToString());
		}
		return MakeError(FString::Printf(TEXT("Unknown base weapon '%s' (supported: %s)"),
			*Recipe.BaseWeapon.ToString(), *FString::Join(Names, TEXT(", "))));
	}
	for (const FTunerWeaponCopySource& Source : Table->Copies)
	{
		if (!FPackageName::DoesPackageExist(Source.SourcePackage))
		{
			return MakeError(FString::Printf(TEXT("Unknown base weapon '%s': base asset missing %s"),
				*Recipe.BaseWeapon.ToString(), *Source.SourcePackage));
		}
	}

	// 2. 이름 규칙
	TValueOrError<void, FString> IdCheck = CheckWeaponId(Recipe.NewWeaponId);
	if (IdCheck.HasError())
	{
		return MakeError(IdCheck.StealError());
	}

	// 2-1. 외형 색(S6.5): 있으면 외형 사슬도 복제 세트에 넣는다.
	TValueOrError<TOptional<FLinearColor>, FString> Tint = ParseTint(Recipe.Tint);
	if (Tint.HasError())
	{
		return MakeError(Tint.StealError());
	}
	const bool bCopyAppearance = Tint.GetValue().IsSet();
	if (bCopyAppearance)
	{
		if (Table->AppearanceCopies.IsEmpty() || Table->TintParameter.IsNone())
		{
			return MakeError(FString::Printf(TEXT("Base weapon %s does not support appearance copy (tint)"), *Recipe.BaseWeapon.ToString()));
		}
		for (const FTunerWeaponCopySource& Source : Table->AppearanceCopies)
		{
			if (!FPackageName::DoesPackageExist(Source.SourcePackage))
			{
				return MakeError(FString::Printf(TEXT("Unknown base weapon '%s': base appearance asset missing %s"),
					*Recipe.BaseWeapon.ToString(), *Source.SourcePackage));
			}
		}
	}
	TArray<FTunerWeaponCopySource> CopySources = Table->Copies;
	if (bCopyAppearance)
	{
		CopySources.Append(Table->AppearanceCopies);
	}

	// 2-2. 전투 프로필(v0.7 S6): 레시피 Combat이 있으면 기반 프로필도 복제 세트에 넣는다.
	TSet<FString> CombatSourcePackages;
	for (const FTunerWeaponCopySource& Source : Table->CombatCopies)
	{
		CombatSourcePackages.Add(Source.SourcePackage);
	}
	const bool bCopyCombat = !Recipe.Combat.IsEmpty();
	if (bCopyCombat)
	{
		if (Table->CombatCopies.IsEmpty())
		{
			return MakeError(FString::Printf(TEXT("Base weapon %s has no combat profile to copy (Combat must be empty)"), *Recipe.BaseWeapon.ToString()));
		}
		for (const FTunerWeaponCopySource& Source : Table->CombatCopies)
		{
			if (!FPackageName::DoesPackageExist(Source.SourcePackage))
			{
				return MakeError(FString::Printf(TEXT("Base weapon %s combat profile missing %s"), *Recipe.BaseWeapon.ToString(), *Source.SourcePackage));
			}
		}
		CopySources.Append(Table->CombatCopies);
	}

	// 3. 대상 폴더
	FTunerWeaponPlan Plan;
	Plan.Recipe = Recipe;
	Plan.bCopyAppearance = bCopyAppearance;
	Plan.bCopyCombat = bCopyCombat;
	if (bCopyAppearance)
	{
		Plan.TintColor = Tint.GetValue().GetValue();
		Plan.TintParameter = Table->TintParameter;
	}
	Plan.DestFolder = FString::Printf(TEXT("%s/%s"), *Env.DestRoot, *Recipe.NewWeaponId);
	const bool bFolderExists = Env.FolderExists ? Env.FolderExists(Plan.DestFolder) : DefaultFolderExists(Plan.DestFolder);
	if (bFolderExists)
	{
		return MakeError(FString::Printf(TEXT("Target folder exists: %s"), *Plan.DestFolder));
	}

	// 복제 표 -> 사본 이름
	TMap<FString, FString> SourceToDest;
	TMap<FName, FString> RoleToDest;
	for (const FTunerWeaponCopySource& Source : CopySources)
	{
		TValueOrError<FString, FString> Dest = MakeDestPackageName(Source.SourcePackage, Recipe.BaseWeapon, Recipe.NewWeaponId, Plan.DestFolder);
		if (Dest.HasError())
		{
			return MakeError(Dest.StealError());
		}
		FTunerWeaponCopyEntry& Entry = Plan.Copies.AddDefaulted_GetRef();
		Entry.Role = Source.Role;
		Entry.SourcePackage = Source.SourcePackage;
		Entry.DestPackage = Dest.GetValue();
		SourceToDest.Add(Source.SourcePackage, Entry.DestPackage);
		RoleToDest.Add(Source.Role, Entry.DestPackage);
	}

	// 4·5. 스탯: 기반 무기 스탯이고 복제 세트 안의 에셋이어야 하며, 안전 범위 안.
	const FString BasePrefix = Recipe.BaseWeapon.ToString() + TEXT(".");
	TSet<FName> SeenStats;
	for (const FTunerStatOverride& Override : Recipe.StatOverrides)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Override.StatId);
		const FString StatName = Override.StatId.ToString();
		if (!Desc || !StatName.StartsWith(BasePrefix, ESearchCase::CaseSensitive))
		{
			return MakeError(FString::Printf(TEXT("Unsupported stat '%s' for base weapon %s"), *StatName, *Recipe.BaseWeapon.ToString()));
		}
		if (SeenStats.Contains(Override.StatId))
		{
			return MakeError(FString::Printf(TEXT("Unsupported stat '%s': duplicated in recipe"), *StatName));
		}
		SeenStats.Add(Override.StatId);

		const FString StatPackage = FPackageName::ObjectPathToPackageName(Desc->ObjectPath);
		if (CombatSourcePackages.Contains(StatPackage))
		{
			return MakeError(FString::Printf(TEXT("Combat stat '%s' must be in Recipe.Combat, not StatOverrides"), *StatName));
		}
		const FString* DestPackage = SourceToDest.Find(StatPackage);
		if (!DestPackage)
		{
			return MakeError(FString::Printf(TEXT("Unsupported stat '%s': asset %s is not in the copy set"), *StatName, *StatPackage));
		}
		TValueOrError<void, FString> Range = LyraTuner::CheckValue(*Desc, Override.Value);
		if (Range.HasError())
		{
			return MakeError(Range.StealError());
		}
		TValueOrError<double, FString> Current = LyraTuner::ReadStat(Override.StatId);
		if (Current.HasError())
		{
			return MakeError(Current.StealError());
		}

		FTunerWeaponStatChange& Change = Plan.StatChanges.AddDefaulted_GetRef();
		Change.BaseStatId = Override.StatId;
		Change.NewStatId = FName(*(Recipe.NewWeaponId + TEXT(".") + StatName.RightChop(BasePrefix.Len())));
		Change.NewObjectPath = RemapObjectPath(Desc->ObjectPath, StatPackage, *DestPackage);
		Change.PropertyPath = Desc->PropertyPath;
		Change.OldValue = Current.GetValue();
		Change.NewValue = Override.Value;
	}

	// 5-1. 전투 스탯(v0.7 S6): 기반 무기 전투 스탯만, 안전 범위(점사 수는 정수) 안.
	TMap<FString, double> CombatPropertyOverrides;
	for (const FTunerStatOverride& Override : Recipe.Combat)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Override.StatId);
		const FString StatName = Override.StatId.ToString();
		const FString StatPackage = Desc ? FPackageName::ObjectPathToPackageName(Desc->ObjectPath) : FString();
		if (!Desc || !StatName.StartsWith(BasePrefix, ESearchCase::CaseSensitive) || !CombatSourcePackages.Contains(StatPackage))
		{
			return MakeError(FString::Printf(TEXT("Unsupported combat stat '%s' for base weapon %s (use %sRecoil*/Burst* stats)"),
				*StatName, *Recipe.BaseWeapon.ToString(), *BasePrefix));
		}
		if (SeenStats.Contains(Override.StatId))
		{
			return MakeError(FString::Printf(TEXT("Unsupported combat stat '%s': duplicated in recipe"), *StatName));
		}
		SeenStats.Add(Override.StatId);
		TValueOrError<void, FString> Range = LyraTuner::CheckValue(*Desc, Override.Value);
		if (Range.HasError())
		{
			return MakeError(Range.StealError());
		}
		TValueOrError<double, FString> Current = LyraTuner::ReadStat(Override.StatId);
		if (Current.HasError())
		{
			return MakeError(Current.StealError());
		}
		const FString& DestPackage = SourceToDest.FindChecked(StatPackage);
		FTunerWeaponStatChange& Change = Plan.StatChanges.AddDefaulted_GetRef();
		Change.BaseStatId = Override.StatId;
		Change.NewStatId = FName(*(Recipe.NewWeaponId + TEXT(".") + StatName.RightChop(BasePrefix.Len())));
		Change.NewObjectPath = RemapObjectPath(Desc->ObjectPath, StatPackage, DestPackage);
		Change.PropertyPath = Desc->PropertyPath;
		Change.OldValue = Current.GetValue();
		Change.NewValue = Override.Value;
		CombatPropertyOverrides.Add(Desc->PropertyPath, Override.Value);
	}
	if (bCopyCombat)
	{
		Plan.CombatInstanceClassPath = MakeCopyClassPath(*Table, WeaponInstanceRole, Recipe.NewWeaponId, Plan.DestFolder);
		if (Plan.CombatInstanceClassPath.IsEmpty())
		{
			return MakeError(FString::Printf(TEXT("Copy table for %s has no weapon instance for the combat profile"), *Recipe.BaseWeapon.ToString()));
		}
	}

	// 6. 출처
	TValueOrError<TArray<FTunerSourceRef>, FString> Sources = LyraTuner::Grounding::ResolveSources(Recipe.SourceIds);
	if (Sources.HasError())
	{
		return MakeError(Sources.StealError());
	}
	Plan.Sources = Sources.StealValue();

	// 참조: 디스크 의존성(AssetRegistry). 복제 세트 안 -> 교체, 밖 -> 공유. 네이티브(/Script) 제외.
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
	{
		TArray<FName> Dependencies;
		Registry.GetDependencies(FName(*Copy.SourcePackage), Dependencies);
		Dependencies.Sort(FNameLexicalLess());
		for (const FName Dependency : Dependencies)
		{
			const FString Dep = Dependency.ToString();
			if (Dep.StartsWith(TEXT("/Script/")))
			{
				continue;
			}
			FTunerWeaponRef Ref;
			Ref.Referencer = Copy.DestPackage;
			Ref.OriginalTarget = Dep;
			if (const FString* NewTarget = SourceToDest.Find(Dep))
			{
				Ref.NewTarget = *NewTarget;
				Plan.Rewires.Add(Ref);
			}
			else
			{
				Plan.Shared.Add(Ref);
			}
		}
	}
	for (const FTunerInheritedRewire& Inherited : Table->InheritedRewires)
	{
		const FString* Referencer = RoleToDest.Find(Inherited.ReferencerRole);
		const FString* Target = RoleToDest.Find(Inherited.TargetRole);
		const FTunerWeaponCopySource* TargetSource = Table->Copies.FindByPredicate(
			[&Inherited](const FTunerWeaponCopySource& S) { return S.Role == Inherited.TargetRole; });
		if (!Referencer || !Target || !TargetSource)
		{
			return MakeError(FString::Printf(TEXT("Copy table for %s has a broken inherited rewire"), *Recipe.BaseWeapon.ToString()));
		}
		FTunerWeaponRef& Ref = Plan.Rewires.AddDefaulted_GetRef();
		Ref.Referencer = *Referencer;
		Ref.OriginalTarget = TargetSource->SourcePackage;
		Ref.NewTarget = *Target;
		Ref.bInherited = true;
		Ref.PropertyName = Inherited.PropertyName;
	}

	// 미리보기: 탄퍼짐 시뮬(무기 인스턴스 스탯만 반영), 처치 발 수(데미지 스탯).
	bool bHasSpread = false;
	TValueOrError<FTunerSpreadParams, FString> SpreadParams = LyraTuner::Spread::ReadSpreadParams(Recipe.BaseWeapon);
	if (SpreadParams.HasValue())
	{
		FTunerSpreadParams After = SpreadParams.GetValue();
		const FString InstancePath = LyraTuner::Spread::GetInstanceClassPath(Recipe.BaseWeapon);
		for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
		{
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Change.BaseStatId);
			if (Desc && Desc->ObjectPath == InstancePath)
			{
				TValueOrError<void, FString> Set = LyraTuner::Spread::SetParam(After, Change.PropertyPath, Change.NewValue);
				if (Set.HasError())
				{
					return MakeError(Set.StealError());
				}
			}
		}
		FTunerFireScenario Scenario;
		Plan.SpreadBefore = Summarize(LyraTuner::Spread::Simulate(SpreadParams.GetValue(), Scenario));
		Plan.SpreadAfter = Summarize(LyraTuner::Spread::Simulate(After, Scenario));
		bHasSpread = true;
	}

	bool bHasKill = false;
	TValueOrError<FTunerDamageParams, FString> DamageParams = LyraTuner::Damage::ReadDamageParams(Recipe.BaseWeapon);
	if (DamageParams.HasValue())
	{
		FTunerDamageParams After = DamageParams.GetValue();
		const FName DamageStat = LyraTuner::Damage::GetDamageStatId(Recipe.BaseWeapon);
		for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
		{
			if (Change.BaseStatId == DamageStat)
			{
				After.BaseDamage = Change.NewValue;
			}
		}
		Plan.KillBefore = SummarizeKill(DamageParams.GetValue());
		Plan.KillAfter = SummarizeKill(After);
		bHasKill = true;
	}

	if (bCopyCombat)
	{
		TValueOrError<FTunerRecoilReport, FString> Before = LyraTuner::Recoil::SimulateWeapon(Recipe.BaseWeapon, CombatPreviewShots, 0.0);
		if (Before.HasError())
		{
			return MakeError(FString::Printf(TEXT("Combat preview failed: %s"), *Before.GetError()));
		}
		TValueOrError<FTunerRecoilReport, FString> After = LyraTuner::Recoil::SimulateWeaponOverride(Recipe.BaseWeapon, CombatPreviewShots, 0.0,
			CombatPropertyOverrides);
		if (After.HasError())
		{
			return MakeError(FString::Printf(TEXT("Combat preview failed: %s"), *After.GetError()));
		}
		const auto BurstCountOf = [](const FTunerRecoilReport& Report) { return Report.Result.BurstCount; };
		Plan.CombatBefore = SummarizeCombat(Before.GetValue().Result, BurstCountOf(Before.GetValue()));
		Plan.CombatAfter = SummarizeCombat(After.GetValue().Result, BurstCountOf(After.GetValue()));
	}

	Plan.PlanId = FGuid::NewGuid();
	Plan.Markdown = BuildMarkdown(Plan, bHasSpread, bHasKill);
	PlanStore().Add(Plan.PlanId, Plan);
	UE_LOG(LogLyraTunerWeapon, Log, TEXT("PlanWeapon %s (%s)\n%s"), *Recipe.NewWeaponId, *Plan.PlanId.ToString(), *Plan.Markdown);
	return MakeValue(MoveTemp(Plan));
}

TOptional<FTunerWeaponPlan> LyraTuner::Weapon::FindWeaponPlan(const FGuid& PlanId)
{
	if (const FTunerWeaponPlan* Found = LyraTunerWeaponPlanImpl::PlanStore().Find(PlanId))
	{
		return *Found;
	}
	return TOptional<FTunerWeaponPlan>();
}

TOptional<FTunerWeaponPlan> LyraTuner::Weapon::TakeWeaponPlan(const FGuid& PlanId)
{
	FTunerWeaponPlan Plan;
	if (LyraTunerWeaponPlanImpl::PlanStore().RemoveAndCopyValue(PlanId, Plan))
	{
		return Plan;
	}
	return TOptional<FTunerWeaponPlan>();
}

FString LyraTuner::Weapon::MakeCopyClassPath(const FTunerWeaponCopyTable& Table, FName Role, const FString& WeaponId, const FString& DestFolder)
{
	const FTunerWeaponCopySource* Source = Table.Copies.FindByPredicate([Role](const FTunerWeaponCopySource& S) { return S.Role == Role; });
	if (!Source)
	{
		return FString();
	}
	TValueOrError<FString, FString> Dest = MakeDestPackageName(Source->SourcePackage, Table.BaseWeapon, WeaponId, DestFolder);
	return Dest.HasValue() ? FString::Printf(TEXT("%s.%s_C"), *Dest.GetValue(), *FPackageName::GetShortName(Dest.GetValue())) : FString();
}

bool LyraTuner::Weapon::HasCombatCopy(const FTunerWeaponCopyTable& Table, const FString& WeaponId, const FString& DestFolder)
{
	for (const FTunerWeaponCopySource& Source : Table.CombatCopies)
	{
		TValueOrError<FString, FString> Dest = MakeDestPackageName(Source.SourcePackage, Table.BaseWeapon, WeaponId, DestFolder);
		if (Dest.HasValue() && (FPackageName::DoesPackageExist(Dest.GetValue()) || FindPackage(nullptr, *Dest.GetValue())))
		{
			return true;
		}
	}
	return false;
}

TArray<FTunerStatDesc> LyraTuner::Weapon::MakeGeneratedStatDescs(FName BaseWeapon, const FString& NewWeaponId, const FString& DestFolder)
{
	using namespace LyraTunerWeaponPlanImpl;

	TArray<FTunerStatDesc> Out;
	const FTunerWeaponCopyTable* Table = FindCopyTable(BaseWeapon);
	if (!Table)
	{
		return Out;
	}
	const FString BasePrefix = BaseWeapon.ToString() + TEXT(".");
	const bool bHasCombat = HasCombatCopy(*Table, NewWeaponId, DestFolder);
	for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
	{
		const FString StatName = Desc.StatId.ToString();
		if (FTunerStatRegistry::IsGenerated(Desc.StatId) || !StatName.StartsWith(BasePrefix, ESearchCase::CaseSensitive))
		{
			continue;
		}
		const FString StatPackage = FPackageName::ObjectPathToPackageName(Desc.ObjectPath);
		const auto IsSource = [&StatPackage](const FTunerWeaponCopySource& S) { return S.SourcePackage == StatPackage; };
		if (!Table->Copies.ContainsByPredicate(IsSource) && !(bHasCombat && Table->CombatCopies.ContainsByPredicate(IsSource)))
		{
			continue;
		}
		TValueOrError<FString, FString> Dest = MakeDestPackageName(StatPackage, BaseWeapon, NewWeaponId, DestFolder);
		if (Dest.HasError())
		{
			continue;
		}
		FTunerStatDesc& Copy = Out.Add_GetRef(Desc);
		Copy.StatId = FName(*(NewWeaponId + TEXT(".") + StatName.RightChop(BasePrefix.Len())));
		Copy.DisplayName = FText::FromString(Desc.DisplayName.ToString().Replace(*BaseWeapon.ToString(), *NewWeaponId));
		Copy.ObjectPath = RemapObjectPath(Desc.ObjectPath, StatPackage, Dest.GetValue());
	}
	return Out;
}

int32 LyraTuner::Weapon::RegisterGeneratedWeapons(const FString& DestRoot)
{
	FString RootDir;
	if (!FPackageName::TryConvertLongPackageNameToFilename(DestRoot, RootDir) || !IFileManager::Get().DirectoryExists(*RootDir))
	{
		return 0;
	}
	TArray<FString> SubDirs;
	IFileManager::Get().FindFiles(SubDirs, *FPaths::Combine(RootDir, TEXT("*")), /*Files*/ false, /*Directories*/ true);

	int32 Registered = 0;
	for (const FString& WeaponId : SubDirs)
	{
		if (WeaponId.StartsWith(TEXT("_")))
		{
			continue;
		}
		const FString DestFolder = FString::Printf(TEXT("%s/%s"), *DestRoot, *WeaponId);
		for (const FTunerWeaponCopyTable& Table : LyraTunerWeaponPlanImpl::CopyTables())
		{
			const bool bComplete = Algo::AllOf(Table.Copies, [&](const FTunerWeaponCopySource& Source)
			{
				TValueOrError<FString, FString> Dest = MakeDestPackageName(Source.SourcePackage, Table.BaseWeapon, WeaponId, DestFolder);
				return Dest.HasValue() && FPackageName::DoesPackageExist(Dest.GetValue());
			});
			if (bComplete)
			{
				TValueOrError<int32, FString> Count = RegisterGeneratedRuntime(Table.BaseWeapon, WeaponId, DestFolder);
				if (Count.HasError())
				{
					UE_LOG(LogLyraTunerWeapon, Warning, TEXT("Generated weapon %s (base %s) not registered: %s"), *WeaponId, *Table.BaseWeapon.ToString(), *Count.GetError());
					break;
				}
				UE_LOG(LogLyraTunerWeapon, Log, TEXT("Generated weapon %s (base %s): %d stats + sim registered"), *WeaponId, *Table.BaseWeapon.ToString(), Count.GetValue());
				++Registered;
				break;
			}
		}
	}
	return Registered;
}

TValueOrError<int32, FString> LyraTuner::Weapon::RegisterGeneratedRuntime(FName BaseWeapon, const FString& WeaponId, const FString& DestFolder)
{
	const FTunerWeaponCopyTable* Table = FindCopyTable(BaseWeapon);
	if (!Table)
	{
		return MakeError(FString::Printf(TEXT("복제 표 없는 기반 무기 %s"), *BaseWeapon.ToString()));
	}
	// 역할 -> 사본 BP 생성 클래스 경로("<패키지>.<이름>_C")
	const auto ClassPathFor = [&](FName Role) -> FString
	{
		return MakeCopyClassPath(*Table, Role, WeaponId, DestFolder);
	};

	const int32 Count = FTunerStatRegistry::RegisterGenerated(MakeGeneratedStatDescs(BaseWeapon, WeaponId, DestFolder));
	TValueOrError<void, FString> Sim = LyraTuner::Spread::RegisterGeneratedWeapon(FName(*WeaponId), BaseWeapon,
		ClassPathFor(TEXT("WeaponInstance")), ClassPathFor(TEXT("FireAbility")), ClassPathFor(TEXT("ItemDefinition")));
	if (Sim.HasError())
	{
		FTunerStatRegistry::UnregisterGenerated(WeaponId);
		return MakeError(Sim.StealError());
	}
	return MakeValue(Count);
}

void LyraTuner::Weapon::UnregisterGeneratedRuntime(const FString& WeaponId)
{
	FTunerStatRegistry::UnregisterGenerated(WeaponId);
	LyraTuner::Spread::UnregisterGeneratedWeapon(FName(*WeaponId));
}

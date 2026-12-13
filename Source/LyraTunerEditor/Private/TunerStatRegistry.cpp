#include "TunerStatRegistry.h"

#include "TunerStatAccessor.h"

namespace
{
	TArray<FTunerStatDesc> MakeStats()
	{
		TArray<FTunerStatDesc> Stats;

		FTunerStatDesc& RifleAim = Stats.AddDefaulted_GetRef();
		RifleAim.StatId = TEXT("Rifle.AimingSpreadMultiplier");
		RifleAim.DisplayName = NSLOCTEXT("LyraTuner", "RifleAimingSpread", "Rifle aiming spread multiplier");
		RifleAim.AccessorType = TEXT("PropertyPath");
		RifleAim.ObjectPath = TEXT("/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C");
		RifleAim.PropertyPath = TEXT("SpreadAngleMultiplier_Aiming");
		RifleAim.Min = 0.3;
		RifleAim.Max = 1.0;
		RifleAim.PostApply = ETunerPostApplyAction::ReEquipWeapon;

		// 탄퍼짐 배율 스탯. 안전 범위는 엔진 ClampMin이 없어 임의로 정함(12-04 사용자 승인).
		auto AddSpreadMultiplier = [&Stats](const TCHAR* StatId, FText DisplayName, const TCHAR* ObjectPath,
			const TCHAR* PropertyPath, double Min, double Max)
		{
			FTunerStatDesc& Desc = Stats.AddDefaulted_GetRef();
			Desc.StatId = StatId;
			Desc.DisplayName = MoveTemp(DisplayName);
			Desc.AccessorType = TEXT("PropertyPath");
			Desc.ObjectPath = ObjectPath;
			Desc.PropertyPath = PropertyPath;
			Desc.Min = Min;
			Desc.Max = Max;
			Desc.PostApply = ETunerPostApplyAction::ReEquipWeapon;
		};

		const TCHAR* RiflePath = TEXT("/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C");
		const TCHAR* PistolPath = TEXT("/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol.B_WeaponInstance_Pistol_C");

		AddSpreadMultiplier(TEXT("Pistol.AimingSpreadMultiplier"),
			NSLOCTEXT("LyraTuner", "PistolAimingSpread", "Pistol aiming spread multiplier"),
			PistolPath, TEXT("SpreadAngleMultiplier_Aiming"), 0.3, 1.0);
		AddSpreadMultiplier(TEXT("Rifle.StandingStillSpreadMultiplier"),
			NSLOCTEXT("LyraTuner", "RifleStandingStillSpread", "Rifle standing-still spread multiplier"),
			RiflePath, TEXT("SpreadAngleMultiplier_StandingStill"), 0.5, 1.0);
		AddSpreadMultiplier(TEXT("Pistol.StandingStillSpreadMultiplier"),
			NSLOCTEXT("LyraTuner", "PistolStandingStillSpread", "Pistol standing-still spread multiplier"),
			PistolPath, TEXT("SpreadAngleMultiplier_StandingStill"), 0.5, 1.0);

		// 상수 커브(키 1개) 스탯: 무기 인스턴스 FRuntimeFloatCurve의 0번 키 값. ExternalCurve 없음(12-04 MCP 확인).
		// heat 범위는 장착 시 다시 계산되므로 재장착 필요. 안전 범위는 현재 값의 0.5~2.5배(12-04 사용자 승인).
		auto AddCurveKey = [&AddSpreadMultiplier](const TCHAR* StatId, FText DisplayName, const TCHAR* ObjectPath,
			const TCHAR* CurveName, double Min, double Max)
		{
			AddSpreadMultiplier(StatId, MoveTemp(DisplayName), ObjectPath,
				*FString::Printf(TEXT("%s.EditorCurveData.Keys[0].Value"), CurveName), Min, Max);
		};

		AddCurveKey(TEXT("Rifle.CoolDownPerSecond"),
			NSLOCTEXT("LyraTuner", "RifleCoolDown", "Rifle spread heat cooldown per second"),
			RiflePath, TEXT("HeatToCoolDownPerSecondCurve"), 2.0, 10.0);
		AddCurveKey(TEXT("Pistol.CoolDownPerSecond"),
			NSLOCTEXT("LyraTuner", "PistolCoolDown", "Pistol spread heat cooldown per second"),
			PistolPath, TEXT("HeatToCoolDownPerSecondCurve"), 5.0, 25.0);
		AddCurveKey(TEXT("Pistol.HeatPerShot"),
			NSLOCTEXT("LyraTuner", "PistolHeatPerShot", "Pistol spread heat added per shot"),
			PistolPath, TEXT("HeatToHeatPerShotCurve"), 6.0, 30.0);

		// 데미지 스탯: 데미지 GE의 LyraDamageExecution이 캡처하는 BaseDamage(AddBase) ScalableFloat.
		// GA가 사격마다 GE CDO로 스펙을 만들므로(GameplayAbility.cpp:2032) 다음 사격부터 반영된다고 추정(PIE 미검증).
		// 안전 범위는 현재 값의 0.5~2.5배(12-04 사용자 승인).
		auto AddDamage = [&Stats](const TCHAR* StatId, FText DisplayName, const TCHAR* ObjectPath, double Min, double Max)
		{
			FTunerStatDesc& Desc = Stats.AddDefaulted_GetRef();
			Desc.StatId = StatId;
			Desc.DisplayName = MoveTemp(DisplayName);
			Desc.AccessorType = TEXT("PropertyPath");
			Desc.ObjectPath = ObjectPath;
			Desc.PropertyPath = TEXT("Executions[0].CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value");
			Desc.Min = Min;
			Desc.Max = Max;
			Desc.PostApply = ETunerPostApplyAction::None;
		};

		AddDamage(TEXT("Rifle.Damage"), NSLOCTEXT("LyraTuner", "RifleDamage", "Rifle base damage per bullet"),
			TEXT("/ShooterCore/Weapons/Rifle/GE_Damage_RifleAuto.GE_Damage_RifleAuto_C"), 6.0, 30.0);
		AddDamage(TEXT("Pistol.Damage"), NSLOCTEXT("LyraTuner", "PistolDamage", "Pistol base damage per bullet"),
			TEXT("/Game/Weapons/Pistol/GE_Damage_Pistol.GE_Damage_Pistol_C"), 9.0, 45.0);

		// 탄창 크기: 아이템 정의의 SetStats 프래그먼트(MagazineSize·MagazineAmmo 함께). 새로 만든 아이템부터 반영
		// (InventoryFragment_SetStats.cpp:9). 안전 범위는 현재 값의 0.5~2.5배(12-04 사용자 승인).
		auto AddMagazine = [&Stats](const TCHAR* StatId, FText DisplayName, const TCHAR* ObjectPath, double Min, double Max)
		{
			FTunerStatDesc& Desc = Stats.AddDefaulted_GetRef();
			Desc.StatId = StatId;
			Desc.DisplayName = MoveTemp(DisplayName);
			Desc.AccessorType = TEXT("MagazineStats");
			Desc.ObjectPath = ObjectPath;
			Desc.PropertyPath = TEXT("InitialItemStats");
			Desc.Min = Min;
			Desc.Max = Max;
			Desc.PostApply = ETunerPostApplyAction::NewItemOnly;
		};

		AddMagazine(TEXT("Rifle.MagazineSize"), NSLOCTEXT("LyraTuner", "RifleMagazine", "Rifle magazine size"),
			TEXT("/ShooterCore/Weapons/Rifle/ID_Rifle.ID_Rifle_C"), 15.0, 75.0);
		AddMagazine(TEXT("Pistol.MagazineSize"), NSLOCTEXT("LyraTuner", "PistolMagazine", "Pistol magazine size"),
			TEXT("/ShooterCore/Weapons/Pistol/ID_Pistol.ID_Pistol_C"), 6.0, 30.0);

		// v0.7 반동 스탯: 전투 프로필 에셋(Plugins/LyraTuner/Content/Combat/CP_<Id>) 값. PostApply None: 런타임
		// subsystem이 커밋마다 프로필 값을 다시 읽으므로(TunerCombatSubsystem.cpp OnAbilityCommitted, S4 R1) 승인 적용값은 다음 발부터 반영. 안전 범위는 첫 값(S2 승인)의 0.5~2.5배(12-10 사용자 승인).
		auto AddRecoil = [&Stats](const TCHAR* WeaponId, const TCHAR* Suffix, FText DisplayName, const TCHAR* PropertyPath, double Initial)
		{
			FTunerStatDesc& Desc = Stats.AddDefaulted_GetRef();
			Desc.StatId = *FString::Printf(TEXT("%s.%s"), WeaponId, Suffix);
			Desc.DisplayName = MoveTemp(DisplayName);
			Desc.AccessorType = TEXT("CombatProfile");
			Desc.ObjectPath = FString::Printf(TEXT("/LyraTuner/Combat/CP_%s.CP_%s"), WeaponId, WeaponId);
			Desc.PropertyPath = PropertyPath;
			Desc.Min = Initial * 0.5;
			Desc.Max = Initial * 2.5;
			Desc.PostApply = ETunerPostApplyAction::None;
		};
		auto AddRecoilSet = [&AddRecoil](const TCHAR* WeaponId, double Vertical, double Horizontal, double FirstShot, double Delay, double Rate)
		{
			AddRecoil(WeaponId, TEXT("RecoilVerticalKick"), FText::Format(NSLOCTEXT("LyraTuner", "RecoilVertical", "{0} recoil vertical kick per shot (deg)"),
				FText::FromString(WeaponId)), TEXT("VerticalKickDeg"), Vertical);
			AddRecoil(WeaponId, TEXT("RecoilHorizontalKick"), FText::Format(NSLOCTEXT("LyraTuner", "RecoilHorizontal", "{0} recoil horizontal kick range (+-deg)"),
				FText::FromString(WeaponId)), TEXT("HorizontalKickDeg"), Horizontal);
			AddRecoil(WeaponId, TEXT("RecoilFirstShotScale"), FText::Format(NSLOCTEXT("LyraTuner", "RecoilFirstShot", "{0} recoil first shot scale"),
				FText::FromString(WeaponId)), TEXT("FirstShotScale"), FirstShot);
			AddRecoil(WeaponId, TEXT("RecoilRecoveryDelay"), FText::Format(NSLOCTEXT("LyraTuner", "RecoilDelay", "{0} recoil recovery delay (s)"),
				FText::FromString(WeaponId)), TEXT("RecoveryDelay"), Delay);
			AddRecoil(WeaponId, TEXT("RecoilRecoveryRate"), FText::Format(NSLOCTEXT("LyraTuner", "RecoilRate", "{0} recoil recovery rate (deg/s)"),
				FText::FromString(WeaponId)), TEXT("RecoveryRateDegPerSec"), Rate);
		};
		AddRecoilSet(TEXT("Rifle"), 0.45, 0.2, 1.3, 0.15, 10.0);
		AddRecoilSet(TEXT("Pistol"), 1.2, 0.3, 1.0, 0.1, 15.0);

		// v0.7 S5 점사 스탯: 같은 프로필 에셋. 현재 값이 0(끔)이라 0.5~2.5배 규칙을 못 써 고정 범위(12-11 사용자 승인):
		// BurstCount 0~5(정수, 0 = 끔), BurstCooldown 0.1~1.0s. 런타임이 커밋마다 다시 읽어 다음 점사부터 반영(PostApply None).
		auto AddBurstSet = [&Stats](const TCHAR* WeaponId)
		{
			auto Add = [&Stats, WeaponId](const TCHAR* Suffix, FText DisplayName, const TCHAR* PropertyPath, double Min, double Max, bool bInteger)
			{
				FTunerStatDesc& Desc = Stats.AddDefaulted_GetRef();
				Desc.StatId = *FString::Printf(TEXT("%s.%s"), WeaponId, Suffix);
				Desc.DisplayName = MoveTemp(DisplayName);
				Desc.AccessorType = TEXT("CombatProfile");
				Desc.ObjectPath = FString::Printf(TEXT("/LyraTuner/Combat/CP_%s.CP_%s"), WeaponId, WeaponId);
				Desc.PropertyPath = PropertyPath;
				Desc.Min = Min;
				Desc.Max = Max;
				Desc.PostApply = ETunerPostApplyAction::None;
				Desc.bInteger = bInteger;
			};
			Add(TEXT("BurstCount"), FText::Format(NSLOCTEXT("LyraTuner", "BurstCount", "{0} burst shot count (0 = off, integer)"),
				FText::FromString(WeaponId)), TEXT("BurstCount"), 0.0, 5.0, /*bInteger*/ true);
			Add(TEXT("BurstCooldown"), FText::Format(NSLOCTEXT("LyraTuner", "BurstCooldown", "{0} burst cooldown after last shot (s)"),
				FText::FromString(WeaponId)), TEXT("BurstCooldown"), 0.1, 1.0, /*bInteger*/ false);
		};
		AddBurstSet(TEXT("Rifle"));
		AddBurstSet(TEXT("Pistol"));

		return Stats;
	}

	TMap<FName, TSharedRef<ITunerStatAccessor>>& Accessors()
	{
		static TMap<FName, TSharedRef<ITunerStatAccessor>> Map;
		return Map;
	}
}

namespace LyraTunerStatRegistryImpl
{
	/** 기반 스탯(하드코딩) 뒤에 생성 무기 스탯을 붙인 배열. */
	TArray<FTunerStatDesc>& AllStats()
	{
		static TArray<FTunerStatDesc> Stats = MakeStats();
		return Stats;
	}

	TSet<FName>& GeneratedIds()
	{
		static TSet<FName> Ids;
		return Ids;
	}
}

const TArray<FTunerStatDesc>& FTunerStatRegistry::GetAll()
{
	return LyraTunerStatRegistryImpl::AllStats();
}

int32 FTunerStatRegistry::RegisterGenerated(const TArray<FTunerStatDesc>& Descs)
{
	using namespace LyraTunerStatRegistryImpl;
	int32 Count = 0;
	for (const FTunerStatDesc& Desc : Descs)
	{
		const int32 Existing = AllStats().IndexOfByPredicate([&Desc](const FTunerStatDesc& D) { return D.StatId == Desc.StatId; });
		if (Existing != INDEX_NONE)
		{
			if (!GeneratedIds().Contains(Desc.StatId))
			{
				continue;
			}
			AllStats()[Existing] = Desc;
		}
		else
		{
			AllStats().Add(Desc);
		}
		GeneratedIds().Add(Desc.StatId);
		++Count;
	}
	return Count;
}

int32 FTunerStatRegistry::UnregisterGenerated(const FString& WeaponId)
{
	using namespace LyraTunerStatRegistryImpl;
	const FString Prefix = WeaponId + TEXT(".");
	return AllStats().RemoveAll([&Prefix](const FTunerStatDesc& Desc)
	{
		if (GeneratedIds().Contains(Desc.StatId) && Desc.StatId.ToString().StartsWith(Prefix, ESearchCase::CaseSensitive))
		{
			GeneratedIds().Remove(Desc.StatId);
			return true;
		}
		return false;
	});
}

bool FTunerStatRegistry::IsGenerated(FName StatId)
{
	return LyraTunerStatRegistryImpl::GeneratedIds().Contains(StatId);
}

const FTunerStatDesc* FTunerStatRegistry::Find(FName StatId)
{
	return GetAll().FindByPredicate([StatId](const FTunerStatDesc& Desc) { return Desc.StatId == StatId; });
}

void FTunerStatRegistry::RegisterAccessor(const TSharedRef<ITunerStatAccessor>& Accessor)
{
	Accessors().Add(Accessor->GetType(), Accessor);
}

void FTunerStatRegistry::UnregisterAccessor(FName Type)
{
	Accessors().Remove(Type);
}

TSharedPtr<ITunerStatAccessor> FTunerStatRegistry::FindAccessor(FName Type)
{
	if (const TSharedRef<ITunerStatAccessor>* Found = Accessors().Find(Type))
	{
		return *Found;
	}
	return nullptr;
}

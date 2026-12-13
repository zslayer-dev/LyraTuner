#include "TunerWeaponCreate.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IAssetTools.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "SourceControlHelpers.h"
#include "TunerStatOps.h"
#include "TunerCombatProfile.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponPlan.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerWeaponCreate, Log, All);

#define LOCTEXT_NAMESPACE "LyraTunerWeaponCreate"

namespace LyraTunerWeaponCreateImpl
{
	/** float 프로퍼티를 double로 읽을 때의 오차를 흡수하는 허용치. */
	constexpr double ValueTolerance = 1e-6;

	bool DefaultFolderExists(const FString& PackageFolder)
	{
		if (FAssetRegistryModule::GetRegistry().HasAssets(FName(*PackageFolder), true))
		{
			return true;
		}
		FString Dir;
		return FPackageName::TryConvertLongPackageNameToFilename(PackageFolder, Dir) && IFileManager::Get().DirectoryExists(*Dir);
	}

	/** 메모리에 있는 패키지의 대표 에셋. 삭제됐거나 없으면 nullptr. */
	UObject* FindMainAsset(const FString& PackageName)
	{
		UPackage* Package = FindPackage(nullptr, *PackageName);
		UObject* Asset = Package ? Package->FindAssetInPackage() : nullptr;
		return IsValid(Asset) ? Asset : nullptr;
	}

	UClass* FindGeneratedClass(const FString& PackageName)
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(FindMainAsset(PackageName));
		return Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	}

	bool IsFileAdded(const FString& Filename)
	{
		if (!ISourceControlModule::Get().IsEnabled())
		{
			return false;
		}
		FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(Filename, EStateCacheUsage::ForceUpdate);
		return State.IsValid() && State->IsAdded();
	}

	FString ShortName(const FString& PackageName)
	{
		return FPackageName::GetShortName(PackageName);
	}

	/** 외형 복제의 MI 사본(역할 "Material"). 외형 복제가 아니거나 없으면 nullptr. */
	UMaterialInstanceConstant* FindTintMaterial(const FTunerWeaponPlan& Plan)
	{
		const FTunerWeaponCopyEntry* Entry = Plan.Copies.FindByPredicate([](const FTunerWeaponCopyEntry& C) { return C.Role == TEXT("Material"); });
		return Entry ? Cast<UMaterialInstanceConstant>(FindMainAsset(Entry->DestPackage)) : nullptr;
	}

	/** 전투 프로필 사본(역할 CombatProfile, v0.7 S6). 전투 복제가 아니거나 없으면 nullptr. */
	UTunerCombatProfile* FindCombatProfileCopy(const FTunerWeaponPlan& Plan)
	{
		const FTunerWeaponCopyEntry* Entry = Plan.Copies.FindByPredicate(
			[](const FTunerWeaponCopyEntry& C) { return C.Role == LyraTuner::Weapon::CombatProfileRole; });
		return Entry ? Cast<UTunerCombatProfile>(FindMainAsset(Entry->DestPackage)) : nullptr;
	}

	FString TintHex(const FLinearColor& Color)
	{
		const FColor Srgb = Color.ToFColorSRGB();
		return FString::Printf(TEXT("#%02X%02X%02X"), Srgb.R, Srgb.G, Srgb.B);
	}

	/** 색 비교 허용치(선형 값, sRGB 8비트 왕복 오차 흡수). */
	constexpr float TintTolerance = 1e-3f;

	FString BuildApprovalText(const FTunerWeaponPlan& Plan)
	{
		FString Text = FString::Printf(TEXT("새 무기를 만들까요?\n\n무기: %s (기반 %s)\n폴더: %s\n\n"),
			*Plan.Recipe.NewWeaponId, *Plan.Recipe.BaseWeapon.ToString(), *Plan.DestFolder);

		Text += Plan.bCopyAppearance ? TEXT("복제(수치 사슬 + 외형):\n") : TEXT("복제(수치 사슬):\n");
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			Text += FString::Printf(TEXT("  %s -> %s\n"), *ShortName(Copy.SourcePackage), *ShortName(Copy.DestPackage));
		}
		Text += Plan.bCopyAppearance
			? FString::Printf(TEXT("외형 복제: 색 %s (MI %s)\n"), *TintHex(Plan.TintColor), *Plan.TintParameter.ToString())
			: FString(TEXT("외형: 기반 무기와 공유\n"));
		Text += Plan.bCopyCombat
			? FString::Printf(TEXT("전투 프로필: 복제, 사본이 %s를 가리키게 설정\n  10발 누적 수직 반동 %.3f° -> %.3f°, 점사 %d -> %d\n"),
				*ShortName(FPackageName::ObjectPathToPackageName(Plan.CombatInstanceClassPath)),
				Plan.CombatBefore.VerticalAccumDeg, Plan.CombatAfter.VerticalAccumDeg, Plan.CombatBefore.BurstCount, Plan.CombatAfter.BurstCount)
			: FString(TEXT("전투 프로필: 없음(반동·점사 없음)\n"));

		int32 DiskRewires = 0;
		for (const FTunerWeaponRef& Ref : Plan.Rewires)
		{
			if (Ref.bInherited)
			{
				Text += FString::Printf(TEXT("상속 참조 재연결: %s.%s -> %s\n"),
					*ShortName(Ref.Referencer), *Ref.PropertyName.ToString(), *ShortName(Ref.NewTarget));
			}
			else
			{
				++DiskRewires;
			}
		}
		Text += FString::Printf(TEXT("사본끼리 교체되는 참조: %d개\n"), DiskRewires);

		TArray<FString> SharedNames;
		for (const FTunerWeaponRef& Ref : Plan.Shared)
		{
			SharedNames.AddUnique(ShortName(Ref.OriginalTarget));
		}
		SharedNames.Sort();
		Text += FString::Printf(TEXT("공유(원본 그대로 참조, %d개): %s\n\n"), SharedNames.Num(), *FString::Join(SharedNames, TEXT(", ")));

		if (Plan.StatChanges.IsEmpty())
		{
			Text += TEXT("수치: 기반 무기와 같음\n");
		}
		else
		{
			Text += TEXT("수치:\n");
			for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
			{
				Text += FString::Printf(TEXT("  %s: %g -> %g\n"), *Change.NewStatId.ToString(), Change.OldValue, Change.NewValue);
			}
		}
		Text += FString::Printf(TEXT("퍼짐(조준·정지 10발, 평균°): %.3f -> %.3f\n"), Plan.SpreadBefore.MeanShotDeg, Plan.SpreadAfter.MeanShotDeg);
		Text += FString::Printf(TEXT("처치 발 수(20m 몸통/약점): %d/%d -> %d/%d\n\n"),
			Plan.KillBefore.ShotsToKillBody, Plan.KillBefore.ShotsToKillWeakSpot, Plan.KillAfter.ShotsToKillBody, Plan.KillAfter.ShotsToKillWeakSpot);

		if (Plan.Sources.IsEmpty())
		{
			Text += TEXT("근거: 기획자 지정(근거 문서 없음)\n");
		}
		else
		{
			Text += TEXT("근거:\n");
			for (const FTunerSourceRef& Source : Plan.Sources)
			{
				Text += FString::Printf(TEXT("  %s %s %s\n"), *Source.Id, *Source.DocTitle, *Source.Heading);
			}
		}
		Text += FString::Printf(TEXT("이유: %s\n\n"), Plan.Recipe.Reason.IsEmpty() ? TEXT("(없음)") : *Plan.Recipe.Reason);
		Text += TEXT("'예'를 누르면 위 에셋을 복제해 수치를 적용하고, 저장한 뒤 p4 add(default CL)합니다. 원본 에셋은 바꾸지 않습니다.");
		return Text;
	}

	/** 남은 것 목록(파일, add, 폴더). 비어 있으면 깨끗하게 정리됨. */
	TArray<FString> Cleanup(const FString& WeaponId, const FString& DestFolder, const TArray<FString>& Packages)
	{
		// 스탯 + 시뮬·PIE 무기 표 등록 해제(S5).
		LyraTuner::Weapon::UnregisterGeneratedRuntime(WeaponId);

		TArray<UObject*> Objects;
		for (const FString& Package : Packages)
		{
			if (UObject* Asset = FindMainAsset(Package))
			{
				Objects.Add(Asset);
			}
		}
		if (Objects.Num() > 0)
		{
			// 파일 삭제 + p4 add 되돌림까지 한다(S1 확인). 저장 전(메모리만) 사본도 같은 함수로 정리된다.
			ObjectTools::DeleteObjects(Objects, /*bShowConfirmation*/ false, ObjectTools::EAllowCancelDuringDelete::CancelNotAllowed);
		}

		TArray<FString> Left;
		for (const FString& Package : Packages)
		{
			const FString Filename = USourceControlHelpers::PackageFilename(Package);
			if (FindMainAsset(Package))
			{
				Left.Add(FString::Printf(TEXT("in memory %s"), *Package));
			}
			if (IFileManager::Get().FileExists(*Filename))
			{
				Left.Add(FString::Printf(TEXT("file %s"), *Filename));
			}
			if (IsFileAdded(Filename))
			{
				Left.Add(FString::Printf(TEXT("p4 add %s"), *Filename));
			}
		}

		// 빈 폴더가 남으면 다음 PlanWeapon이 "폴더 있음"으로 거부한다. 비어 있을 때만 지운다(Tree=false).
		FString Dir;
		if (FPackageName::TryConvertLongPackageNameToFilename(DestFolder, Dir) && IFileManager::Get().DirectoryExists(*Dir))
		{
			if (!IFileManager::Get().DeleteDirectory(*Dir, /*RequireExists*/ false, /*Tree*/ false))
			{
				Left.Add(FString::Printf(TEXT("folder %s"), *Dir));
			}
		}
		return Left;
	}

	void PlanAndCreateCommand(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogLyraTunerWeaponCreate, Error, TEXT("Usage: LyraTuner.Weapon.PlanAndCreate <NewWeaponId> <BaseWeapon> [StatId=Value ...] [Tint=#RRGGBB]"));
			return;
		}
		FTunerWeaponRecipe Recipe;
		Recipe.NewWeaponId = Args[0];
		Recipe.BaseWeapon = FName(*Args[1]);
		Recipe.Reason = TEXT("콘솔 명령 LyraTuner.Weapon.PlanAndCreate (기획자 지정)");
		for (int32 i = 2; i < Args.Num(); ++i)
		{
			FString Stat;
			FString Value;
			double Parsed = 0.0;
			if (Args[i].Split(TEXT("="), &Stat, &Value) && Stat == TEXT("Tint"))
			{
				Recipe.Tint = Value;
				continue;
			}
			if (!Args[i].Split(TEXT("="), &Stat, &Value) || !LexTryParseString(Parsed, *Value))
			{
				UE_LOG(LogLyraTunerWeaponCreate, Error, TEXT("Bad argument '%s' (expected StatId=Value)"), *Args[i]);
				return;
			}
			// 전투 스탯(AccessorType CombatProfile)은 레시피 Combat으로(v0.7 S6).
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(FName(*Stat));
			(Desc && Desc->AccessorType == TEXT("CombatProfile") ? Recipe.Combat : Recipe.StatOverrides).Add({ FName(*Stat), Parsed });
		}

		TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe);
		if (Plan.HasError())
		{
			UE_LOG(LogLyraTunerWeaponCreate, Error, TEXT("PlanWeapon rejected: %s"), *Plan.GetError());
			return;
		}
		TValueOrError<FTunerWeaponCreateResult, FString> Created = LyraTuner::Weapon::CreateAndValidateWeapon(Plan.GetValue().PlanId);
		if (Created.HasError())
		{
			UE_LOG(LogLyraTunerWeaponCreate, Error, TEXT("CreateWeapon failed: %s"), *Created.GetError());
			return;
		}
		UE_LOG(LogLyraTunerWeaponCreate, Display, TEXT("CreateWeapon done\n%s"), *Created.GetValue().Markdown);
	}

	static FAutoConsoleCommand GPlanAndCreateCommand(
		TEXT("LyraTuner.Weapon.PlanAndCreate"),
		TEXT("LyraTuner v0.6: 레시피로 계획을 만들고 승인 대화상자를 거쳐 무기를 생성한다. 인자: <NewWeaponId> <BaseWeapon> [StatId=Value ...] [Tint=#RRGGBB]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&PlanAndCreateCommand));
}

bool LyraTuner::Weapon::ShowWeaponApprovalDialog(const FTunerWeaponPlan& Plan)
{
	return FMessageDialog::Open(EAppMsgType::YesNo, FText::FromString(LyraTunerWeaponCreateImpl::BuildApprovalText(Plan)),
		LOCTEXT("WeaponApprovalTitle", "LyraTuner 무기 생성 승인")) == EAppReturnType::Yes;
}

TValueOrError<FTunerWeaponCreateResult, FString> LyraTuner::Weapon::CreateWeapon(const FGuid& PlanId, const FWeaponApprover& Approver)
{
	return CreateWeapon(PlanId, Approver, FTunerWeaponCreateEnv());
}

TValueOrError<FTunerWeaponCreateResult, FString> LyraTuner::Weapon::CreateWeapon(const FGuid& PlanId, const FWeaponApprover& Approver,
	const FTunerWeaponCreateEnv& Env)
{
	using namespace LyraTunerWeaponCreateImpl;

	// 계획은 한 번만 쓴다: 꺼내면서 지운다.
	TOptional<FTunerWeaponPlan> Taken = TakeWeaponPlan(PlanId);
	if (!Taken.IsSet())
	{
		return MakeError(FString::Printf(TEXT("Unknown weapon plan: %s (plans are single-use; run PlanWeapon again)"), *PlanId.ToString()));
	}
	const FTunerWeaponPlan Plan = Taken.GetValue();
	const FString& WeaponId = Plan.Recipe.NewWeaponId;

	// 1. 재검증(TOCTOU). 대화상자 전에 거부한다.
	const bool bSccReady = Env.IsSourceControlReady ? Env.IsSourceControlReady()
		: (ISourceControlModule::Get().IsEnabled() && ISourceControlModule::Get().GetProvider().IsAvailable());
	if (!bSccReady)
	{
		return MakeError(FString(TEXT("Revision control is not enabled or not available in the editor; nothing created")));
	}
	const bool bInPIE = Env.IsPIERunning ? Env.IsPIERunning() : (GEditor && GEditor->IsPlaySessionInProgress());
	if (bInPIE)
	{
		return MakeError(FString(TEXT("Stop PIE before creating a weapon; nothing created")));
	}
	const bool bFolderExists = Env.FolderExists ? Env.FolderExists(Plan.DestFolder) : DefaultFolderExists(Plan.DestFolder);
	if (bFolderExists)
	{
		return MakeError(FString::Printf(TEXT("Stale plan: target folder now exists %s; run PlanWeapon again"), *Plan.DestFolder));
	}
	for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
	{
		const bool bExists = Env.BasePackageExists ? Env.BasePackageExists(Copy.SourcePackage) : FPackageName::DoesPackageExist(Copy.SourcePackage);
		if (!bExists)
		{
			return MakeError(FString::Printf(TEXT("Stale plan: base asset missing %s; run PlanWeapon again"), *Copy.SourcePackage));
		}
	}
	for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
	{
		TValueOrError<double, FString> Now = Env.ReadBaseStat ? Env.ReadBaseStat(Change.BaseStatId) : LyraTuner::ReadStat(Change.BaseStatId);
		if (Now.HasError())
		{
			return MakeError(FString::Printf(TEXT("Stale plan: cannot read %s (%s); run PlanWeapon again"), *Change.BaseStatId.ToString(), *Now.GetError()));
		}
		if (FMath::Abs(Now.GetValue() - Change.OldValue) > ValueTolerance)
		{
			return MakeError(FString::Printf(TEXT("Stale plan: base value of %s changed (plan %g, now %g); run PlanWeapon again"),
				*Change.BaseStatId.ToString(), Change.OldValue, Now.GetValue()));
		}
	}

	// 2. 승인
	if (!Approver || !Approver(Plan))
	{
		return MakeError(FString::Printf(TEXT("Weapon plan %s was rejected by the user; nothing created"), *PlanId.ToString()));
	}

	FTunerWeaponCreateResult Result;
	Result.WeaponId = WeaponId;
	Result.DestFolder = Plan.DestFolder;
	TMap<FString, FString> CopyMap;
	for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
	{
		CopyMap.Add(Copy.SourcePackage, Copy.DestPackage);
		Result.Packages.Add(Copy.DestPackage);
	}

	// 새 파일 자동 add는 복사(AdvancedCopy MarkForAdd)와 저장(EditorEngine 지연 add, EditorEngine.cpp:4392-4409, 4767)
	// 양쪽에서 일어나 default CL에 겹쳐 열리므로, Create가 끝날 때까지(정리 포함) 메모리에서만 끄고 add는 직접 한다.
	UEditorLoadingSavingSettings* LoadSaveSettings = GetMutableDefault<UEditorLoadingSavingSettings>();
	const bool bOldAutoAdd = LoadSaveSettings->bSCCAutoAddNewFiles;
	LoadSaveSettings->bSCCAutoAddNewFiles = false;
	ON_SCOPE_EXIT
	{
		LoadSaveSettings->bSCCAutoAddNewFiles = bOldAutoAdd;
	};

	auto Fail = [&Result, &WeaponId, &Plan](const TCHAR* Stage, const FString& Why) -> TValueOrError<FTunerWeaponCreateResult, FString>
	{
		const TArray<FString> Left = Cleanup(WeaponId, Plan.DestFolder, Result.Packages);
		FString Message = FString::Printf(TEXT("CreateWeapon %s failed at %s: %s; created assets were removed"), *WeaponId, Stage, *Why);
		if (Left.Num() > 0)
		{
			Message += FString::Printf(TEXT(" (cleanup left: %s)"), *FString::Join(Left, TEXT(", ")));
		}
		UE_LOG(LogLyraTunerWeaponCreate, Warning, TEXT("%s"), *Message);
		return MakeError(MoveTemp(Message));
	};

	// 3. 복제
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	bool bCopied = AssetTools.AdvancedCopyPackages(CopyMap, /*bForceAutosave*/ false, /*bCopyOverAllDestinationOverlaps*/ true);
	if (Env.FailAt == ETunerWeaponCreateStage::DuringCopy)
	{
		bCopied = false;
	}
	if (!bCopied)
	{
		return Fail(TEXT("copy"), TEXT("AdvancedCopyPackages returned false"));
	}
	for (const FString& Package : Result.Packages)
	{
		if (!FindMainAsset(Package))
		{
			return Fail(TEXT("copy"), FString::Printf(TEXT("copied asset missing %s"), *Package));
		}
	}
	if (Env.FailAt == ETunerWeaponCreateStage::AfterCopy)
	{
		return Fail(TEXT("after copy"), TEXT("injected failure"));
	}

	// 4. 상속 참조 재연결(부모 BP 기본값을 상속해 AdvancedCopy가 못 바꾸는 참조, 내부 조사 노트 "무기 복제" 후처리 1)
	for (const FTunerWeaponRef& Ref : Plan.Rewires)
	{
		if (!Ref.bInherited)
		{
			continue;
		}
		UClass* ReferencerClass = FindGeneratedClass(Ref.Referencer);
		UClass* TargetClass = FindGeneratedClass(Ref.NewTarget);
		FClassProperty* Property = ReferencerClass ? FindFProperty<FClassProperty>(ReferencerClass, Ref.PropertyName) : nullptr;
		if (!ReferencerClass || !TargetClass || !Property || !TargetClass->IsChildOf(Property->MetaClass))
		{
			return Fail(TEXT("rewire"), FString::Printf(TEXT("cannot set %s.%s to %s"), *Ref.Referencer, *Ref.PropertyName.ToString(), *Ref.NewTarget));
		}
		UObject* CDO = ReferencerClass->GetDefaultObject();
		CDO->Modify();
		Property->SetObjectPropertyValue_InContainer(CDO, TargetClass);
		CDO->MarkPackageDirty();
	}

	// 4-1. 외형 색(S6.5): MI 사본의 벡터 파라미터(에디터 전용 setter, MaterialInstanceConstant.h:96).
	if (Plan.bCopyAppearance)
	{
		UMaterialInstanceConstant* Material = FindTintMaterial(Plan);
		if (!Material)
		{
			return Fail(TEXT("tint"), TEXT("material instance copy missing"));
		}
		Material->Modify();
		Material->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Plan.TintParameter), Plan.TintColor);
		Material->PostEditChange();
		Material->MarkPackageDirty();
	}

	// 4-2. 전투 프로필(v0.7 S6): 사본이 사본 무기 인스턴스 클래스를 가리키게 명시 설정.
	// AdvancedCopy가 소프트 클래스 참조를 바꾸는지 확인하지 않았으므로 상속 참조처럼 직접 넣는다(검증기 규칙 7이 다시 본다).
	if (Plan.bCopyCombat)
	{
		UTunerCombatProfile* Profile = FindCombatProfileCopy(Plan);
		UClass* InstanceClass = FindGeneratedClass(FPackageName::ObjectPathToPackageName(Plan.CombatInstanceClassPath));
		if (!Profile || !InstanceClass)
		{
			return Fail(TEXT("combat profile"), FString::Printf(TEXT("cannot point combat profile copy to %s (profile %s, class %s)"),
				*Plan.CombatInstanceClassPath, Profile ? TEXT("ok") : TEXT("missing"), InstanceClass ? TEXT("ok") : TEXT("missing")));
		}
		Profile->Modify();
		Profile->WeaponInstanceClass = TSoftClassPtr<UObject>(InstanceClass);
		Profile->MarkPackageDirty();
	}
	if (Env.FailAt == ETunerWeaponCreateStage::AfterCombatProfile)
	{
		return Fail(TEXT("combat profile"), TEXT("injected failure"));
	}

	// 5. 생성 무기 스탯·시뮬 등록(S5) + 레시피 수치 기록(메모리)
	TValueOrError<int32, FString> Registered = RegisterGeneratedRuntime(Plan.Recipe.BaseWeapon, WeaponId, Plan.DestFolder);
	if (Registered.HasError())
	{
		return Fail(TEXT("register"), Registered.GetError());
	}
	for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
	{
		TValueOrError<void, FString> Written = LyraTuner::WriteStatInMemory(Change.NewStatId, Change.NewValue);
		if (Written.HasError())
		{
			return Fail(TEXT("stats"), FString::Printf(TEXT("%s: %s"), *Change.NewStatId.ToString(), *Written.GetError()));
		}
	}
	if (Env.FailAt == ETunerWeaponCreateStage::AfterStats)
	{
		return Fail(TEXT("after stats"), TEXT("injected failure"));
	}

	// 6. 저장(Decisions "저장"과 같은 순서: dirty BP 컴파일 -> 저장 -> dirty·BP 상태 확인) -> p4 add(default CL)
	TArray<UPackage*> Packages;
	TArray<UBlueprint*> Blueprints;
	for (const FString& PackageName : Result.Packages)
	{
		UObject* Asset = FindMainAsset(PackageName);
		if (!Asset)
		{
			return Fail(TEXT("save"), FString::Printf(TEXT("asset missing %s"), *PackageName));
		}
		Packages.Add(Asset->GetPackage());
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
		{
			Blueprints.Add(Blueprint);
		}
	}
	for (UBlueprint* Blueprint : Blueprints)
	{
		if (Blueprint->Status == BS_Dirty)
		{
			FKismetEditorUtilities::CompileBlueprint(Blueprint);
		}
		if (Blueprint->Status == BS_Error)
		{
			return Fail(TEXT("compile"), FString::Printf(TEXT("Blueprint %s failed to compile"), *Blueprint->GetName()));
		}
	}
	if (!UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty*/ false))
	{
		return Fail(TEXT("save"), TEXT("SavePackages failed"));
	}
	for (UPackage* Package : Packages)
	{
		if (Package->IsDirty())
		{
			return Fail(TEXT("save"), FString::Printf(TEXT("package still dirty after save %s"), *Package->GetName()));
		}
	}
	for (UBlueprint* Blueprint : Blueprints)
	{
		if (Blueprint->Status == BS_Dirty || Blueprint->Status == BS_Error)
		{
			return Fail(TEXT("save"), FString::Printf(TEXT("Blueprint %s status after save is not up to date"), *Blueprint->GetName()));
		}
	}
	for (UPackage* Package : Packages)
	{
		Result.Files.Add(USourceControlHelpers::PackageFilename(Package));
	}
	// 반환값은 판정에 쓰지 않는다: Perforce 프로바이더가 add를 두 번 실행해 두 번째가 "currently opened for add"(레코드 없음)로
	// false를 돌려준 적이 있다(12-09 RoundTrip 1차, PerforceConnection.cpp RunCommand는 레코드 수로 성공 판정). 아래 파일별 상태로 판정한다.
	if (!USourceControlHelpers::MarkFilesForAdd(Result.Files, /*bSilent*/ true))
	{
		UE_LOG(LogLyraTunerWeaponCreate, Log, TEXT("MarkFilesForAdd returned false; checking per-file state"));
	}
	for (const FString& File : Result.Files)
	{
		if (!IsFileAdded(File))
		{
			return Fail(TEXT("p4 add"), FString::Printf(TEXT("not opened for add %s"), *File));
		}
	}
	if (Env.FailAt == ETunerWeaponCreateStage::AfterAdd)
	{
		return Fail(TEXT("after add"), TEXT("injected failure"));
	}

	// 7. 저장 직후엔 레지스트리 의존성이 비어 있다(S1) -> 동기 스캔.
	FAssetRegistryModule::GetRegistry().ScanFilesSynchronous(Result.Files, /*bForceRescan*/ true);

	// 8. 확인: 레시피 수치, 상속 재연결(컴파일·저장 뒤 CDO 실효값)
	for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
	{
		TValueOrError<double, FString> Read = LyraTuner::ReadStat(Change.NewStatId);
		if (Read.HasError())
		{
			return Fail(TEXT("verify"), Read.GetError());
		}
		double Actual = Read.GetValue();
		if (Env.FailAt == ETunerWeaponCreateStage::AtVerify)
		{
			Actual += 1.0;
		}
		if (FMath::Abs(Actual - Change.NewValue) > ValueTolerance)
		{
			return Fail(TEXT("verify"), FString::Printf(TEXT("%s is %g, expected %g"), *Change.NewStatId.ToString(), Actual, Change.NewValue));
		}
		Result.Stats.Add({ Change.NewStatId, Actual });
	}
	if (Env.FailAt == ETunerWeaponCreateStage::AtVerify && Plan.StatChanges.IsEmpty())
	{
		return Fail(TEXT("verify"), TEXT("injected mismatch"));
	}
	for (const FTunerWeaponRef& Ref : Plan.Rewires)
	{
		if (!Ref.bInherited)
		{
			continue;
		}
		UClass* ReferencerClass = FindGeneratedClass(Ref.Referencer);
		UClass* TargetClass = FindGeneratedClass(Ref.NewTarget);
		FClassProperty* Property = ReferencerClass ? FindFProperty<FClassProperty>(ReferencerClass, Ref.PropertyName) : nullptr;
		const UObject* Value = Property ? Property->GetObjectPropertyValue_InContainer(ReferencerClass->GetDefaultObject()) : nullptr;
		if (!TargetClass || Value != TargetClass)
		{
			return Fail(TEXT("verify"), FString::Printf(TEXT("%s.%s is %s, expected %s"), *Ref.Referencer, *Ref.PropertyName.ToString(),
				*GetPathNameSafe(Value), *Ref.NewTarget));
		}
	}
	if (Plan.bCopyCombat)
	{
		const UTunerCombatProfile* Profile = FindCombatProfileCopy(Plan);
		const FString Actual = Profile ? Profile->WeaponInstanceClass.ToSoftObjectPath().ToString() : FString();
		if (Actual != Plan.CombatInstanceClassPath)
		{
			return Fail(TEXT("verify"), FString::Printf(TEXT("combat profile points to %s, expected %s"),
				Actual.IsEmpty() ? TEXT("(none)") : *Actual, *Plan.CombatInstanceClassPath));
		}
	}
	if (Plan.bCopyAppearance)
	{
		UMaterialInstanceConstant* Material = FindTintMaterial(Plan);
		FLinearColor Actual;
		if (!Material || !Material->GetVectorParameterValue(FHashedMaterialParameterInfo(Plan.TintParameter), Actual, /*bOveriddenOnly*/ true)
			|| !Actual.Equals(Plan.TintColor, TintTolerance))
		{
			return Fail(TEXT("verify"), FString::Printf(TEXT("tint %s is not %s"), *Plan.TintParameter.ToString(), *TintHex(Plan.TintColor)));
		}
	}

	Result.Markdown = FString::Printf(TEXT("## 무기 생성: %s (기반 %s)\n\n폴더: `%s`\n\n### 파일(p4 add, default CL)\n"),
		*WeaponId, *Plan.Recipe.BaseWeapon.ToString(), *Plan.DestFolder);
	for (const FString& File : Result.Files)
	{
		Result.Markdown += FString::Printf(TEXT("- `%s`\n"), *File);
	}
	if (Plan.bCopyAppearance)
	{
		Result.Markdown += FString::Printf(TEXT("\n외형: 복제, MI `%s` = %s\n"), *Plan.TintParameter.ToString(), *TintHex(Plan.TintColor));
	}
	if (Plan.bCopyCombat)
	{
		Result.Markdown += FString::Printf(TEXT("\n전투 프로필: 복제, `WeaponInstanceClass` = `%s`\n"), *Plan.CombatInstanceClassPath);
	}
	Result.Markdown += TEXT("\n### 수치(저장 후 다시 읽음)\n");
	for (const FTunerStatOverride& Stat : Result.Stats)
	{
		Result.Markdown += FString::Printf(TEXT("- %s = %g\n"), *Stat.StatId.ToString(), Stat.Value);
	}
	UE_LOG(LogLyraTunerWeaponCreate, Log, TEXT("%s"), *Result.Markdown);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<FTunerWeaponCreateResult, FString> LyraTuner::Weapon::CreateAndValidateWeapon(const FGuid& PlanId, const FWeaponApprover& Approver)
{
	// CreateWeapon이 계획을 꺼내 지우므로 레시피를 먼저 복사한다(레시피는 디스크에 남지 않음, S4).
	const TOptional<FTunerWeaponPlan> Plan = FindWeaponPlan(PlanId);
	TValueOrError<FTunerWeaponCreateResult, FString> Created = CreateWeapon(PlanId, Approver);
	if (Created.HasError() || !Plan.IsSet())
	{
		return Created;
	}
	FTunerWeaponCreateResult Result = Created.StealValue();
	// 기대값 = 레시피 수치 + 전투 수치(v0.7 S6). 전투 스탯 Id는 프로필 사본이 있을 때만 생성 무기 스탯이다.
	TArray<FTunerStatOverride> Expected = Plan->Recipe.StatOverrides;
	Expected.Append(Plan->Recipe.Combat);
	AttachValidation(Result, ValidateWeapon(Result.WeaponId, Expected, FPaths::GetPath(Plan->DestFolder), Plan->Recipe.Tint));
	return MakeValue(MoveTemp(Result));
}

void LyraTuner::Weapon::AttachValidation(FTunerWeaponCreateResult& Result, const TValueOrError<FTunerWeaponValidation, FString>& Validation)
{
	Result.Markdown += TEXT("\n### 검증(레시피 기준)\n");
	if (Validation.HasError())
	{
		Result.bValidated = false;
		Result.ValidationError = Validation.GetError();
		Result.Markdown += FString::Printf(TEXT("검증 오류: %s\n생성은 되돌리지 않았습니다. ValidateWeapon으로 다시 확인하세요.\n"), *Result.ValidationError);
		return;
	}
	Result.bValidated = true;
	Result.Validation = Validation.GetValue();
	Result.Markdown += Result.Validation.bPassed ? TEXT("전 규칙 통과\n\n")
		: TEXT("**실패 규칙 있음.** 생성은 되돌리지 않았습니다. 삭제 여부는 사람이 정합니다.\n\n");
	Result.Markdown += Result.Validation.Markdown;
}

TValueOrError<void, FString> LyraTuner::Weapon::DeleteGeneratedWeapon(const FString& WeaponId, const FString& DestFolder, const TArray<FString>& Packages)
{
	UEditorLoadingSavingSettings* LoadSaveSettings = GetMutableDefault<UEditorLoadingSavingSettings>();
	const bool bOldAutoAdd = LoadSaveSettings->bSCCAutoAddNewFiles;
	LoadSaveSettings->bSCCAutoAddNewFiles = false;
	ON_SCOPE_EXIT
	{
		LoadSaveSettings->bSCCAutoAddNewFiles = bOldAutoAdd;
	};

	const TArray<FString> Left = LyraTunerWeaponCreateImpl::Cleanup(WeaponId, DestFolder, Packages);
	if (Left.Num() > 0)
	{
		return MakeError(FString::Printf(TEXT("Delete %s left: %s"), *WeaponId, *FString::Join(Left, TEXT(", "))));
	}
	return MakeValue();
}

#undef LOCTEXT_NAMESPACE

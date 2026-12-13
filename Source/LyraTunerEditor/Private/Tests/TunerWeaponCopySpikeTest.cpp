#include "Misc/AutomationTest.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ObjectTools.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "SourceControlHelpers.h"
#include "FileHelpers.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "TunerPIEDriver.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/MaterialInstanceConstant.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.6 S1 스파이크(수동 전용, 에셋을 저장하고 p4 add를 연다).
 * 권총 수치 사슬을 /LyraTuner/Generated/_Spike/Spike/에 AdvancedCopyPackages로 복제하고, 의존성·원본 상태를 로그로 남긴다.
 * 이름이 "LyraTuner."로 시작하지 않아 일반 테스트 실행에 포함되지 않는다.
 * 순서: WeaponCopy -> WeaponCopyPIE -> (PIE 끝난 뒤) WeaponCopyDelete -> 남은 add는 p4 revert(_Spike 아래만 허용).
 */
namespace LyraTunerWeaponCopySpike
{
	static const TCHAR* DestRoot = TEXT("/LyraTuner/Generated/_Spike/Spike");

	/** 원본 패키지 -> 사본 패키지. 이름의 Pistol을 Spike로 바꾼다. bAppearance면 외형 사슬 3개(S6.5)도 넣는다. */
	static TMap<FString, FString> MakeCopyMap(bool bAppearance = false)
	{
		TArray<const TCHAR*> Sources =
		{
			TEXT("/ShooterCore/Weapons/Pistol/ID_Pistol"),
			TEXT("/ShooterCore/Weapons/Pistol/WID_Pistol"),
			TEXT("/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol"),
			TEXT("/ShooterCore/Weapons/Pistol/AbilitySet_ShooterPistol"),
			TEXT("/ShooterCore/Weapons/Pistol/GA_Weapon_Fire_Pistol"),
			TEXT("/Game/Weapons/Pistol/GE_Damage_Pistol"),
		};
		if (bAppearance)
		{
			Sources.Append({
				TEXT("/ShooterCore/Weapons/Pistol/B_Pistol"),
				TEXT("/Game/Weapons/Pistol/Mesh/SK_Pistol"),
				TEXT("/Game/Weapons/Pistol/Materials/MI_Weapon_Pistol"),
			});
		}
		TMap<FString, FString> Map;
		for (const TCHAR* Source : Sources)
		{
			const FString AssetName = FPackageName::GetShortName(Source).Replace(TEXT("Pistol"), TEXT("Spike"));
			Map.Add(Source, FString::Printf(TEXT("%s/%s"), DestRoot, *AssetName));
		}
		return Map;
	}

	static FString DescribeScc(const FString& PackageName)
	{
		if (!ISourceControlModule::Get().IsEnabled())
		{
			return TEXT("scc off");
		}
		const FString File = SourceControlHelpers::PackageFilename(PackageName);
		FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(File, EStateCacheUsage::ForceUpdate);
		if (!State.IsValid())
		{
			return TEXT("state 없음");
		}
		return FString::Printf(TEXT("controlled=%d added=%d checkedout=%d"),
			State->IsSourceControlled() ? 1 : 0, State->IsAdded() ? 1 : 0, State->IsCheckedOut() ? 1 : 0);
	}
}

namespace LyraTunerWeaponCopySpike
{
	/** S6.5 스파이크 색(빨강). 화면에서 권총과 구분되는지 본다. */
	static const FLinearColor SpikeTint(1.0f, 0.05f, 0.05f, 1.0f);
	static const TCHAR* SpikeTintParam = TEXT("Team.WeaponTint");

	/** MI 사본의 색 파라미터를 바꾼다(에디터 전용 setter, MaterialInstanceConstant.h:96). */
	static void ApplySpikeTint(FAutomationTestBase& Test)
	{
		UMaterialInstanceConstant* MIC = LoadObject<UMaterialInstanceConstant>(nullptr,
			*FString::Printf(TEXT("%s/MI_Weapon_Spike.MI_Weapon_Spike"), DestRoot));
		if (!Test.TestNotNull(TEXT("MI 사본"), MIC))
		{
			return;
		}
		FLinearColor Before;
		MIC->GetVectorParameterValue(FHashedMaterialParameterInfo(SpikeTintParam), Before);
		MIC->Modify();
		MIC->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(SpikeTintParam), SpikeTint);
		MIC->PostEditChange();
		MIC->MarkPackageDirty();
		FLinearColor After;
		MIC->GetVectorParameterValue(FHashedMaterialParameterInfo(SpikeTintParam), After);
		Test.AddInfo(FString::Printf(TEXT("[Spike] MI parent=%s %s %s -> %s"),
			*GetPathNameSafe(MIC->Parent), SpikeTintParam, *Before.ToString(), *After.ToString()));
		Test.TestTrue(TEXT("MI 색 적용"), After.Equals(SpikeTint, 1e-4f));
	}

	/** BP 클래스 계층의 메시 컴포넌트 템플릿(SCS + 상속 오버라이드)을 로그로 남긴다. */
	static void LogMeshTemplates(FAutomationTestBase& Test, UClass* ActorClass)
	{
		for (UClass* Class = ActorClass; Class; Class = Class->GetSuperClass())
		{
			UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(Class);
			if (!BPGC)
			{
				break;
			}
			TArray<UActorComponent*> Templates;
			if (BPGC->SimpleConstructionScript)
			{
				for (USCS_Node* Node : BPGC->SimpleConstructionScript->GetAllNodes())
				{
					if (Node && Node->ComponentTemplate)
					{
						Templates.Add(Node->ComponentTemplate);
					}
				}
			}
			const int32 NumScs = Templates.Num();
			if (BPGC->InheritableComponentHandler)
			{
				BPGC->InheritableComponentHandler->GetAllTemplates(Templates);
			}
			for (int32 i = 0; i < Templates.Num(); ++i)
			{
				USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Templates[i]);
				if (!Mesh)
				{
					continue;
				}
				FString Overrides;
				for (const UMaterialInterface* M : Mesh->OverrideMaterials)
				{
					Overrides += GetPathNameSafe(M) + TEXT(" ");
				}
				Test.AddInfo(FString::Printf(TEXT("[Spike]   %s %s template %s mesh=%s overrides=[%s]"),
					*Class->GetName(), i < NumScs ? TEXT("SCS") : TEXT("Inherited"), *Mesh->GetName(),
					*GetPathNameSafe(Mesh->GetSkeletalMeshAsset()), *Overrides));
			}
		}
	}

	/** 외형 사슬 실효값: WID 사본 ActorsToSpawn -> B_ 사본 메시 템플릿 -> SK 사본 머티리얼. */
	static void LogAppearanceChain(FAutomationTestBase& Test)
	{
		UClass* WIDClass = LoadObject<UClass>(nullptr, *FString::Printf(TEXT("%s/WID_Spike.WID_Spike_C"), DestRoot));
		if (Test.TestNotNull(TEXT("WID 사본"), WIDClass))
		{
			UObject* CDO = WIDClass->GetDefaultObject();
			FArrayProperty* Prop = FindFProperty<FArrayProperty>(WIDClass, TEXT("ActorsToSpawn"));
			FStructProperty* Inner = Prop ? CastField<FStructProperty>(Prop->Inner) : nullptr;
			FClassProperty* ActorProp = Inner ? FindFProperty<FClassProperty>(Inner->Struct, TEXT("ActorToSpawn")) : nullptr;
			if (Test.TestNotNull(TEXT("ActorsToSpawn.ActorToSpawn"), ActorProp))
			{
				FScriptArrayHelper Helper(Prop, Prop->ContainerPtrToValuePtr<void>(CDO));
				for (int32 i = 0; i < Helper.Num(); ++i)
				{
					UObject* Actor = ActorProp->GetObjectPropertyValue_InContainer(Helper.GetRawPtr(i));
					Test.AddInfo(FString::Printf(TEXT("[Spike] WID_Spike ActorsToSpawn[%d] = %s"), i, *GetPathNameSafe(Actor)));
				}
			}
		}

		UClass* ActorClass = LoadObject<UClass>(nullptr, *FString::Printf(TEXT("%s/B_Spike.B_Spike_C"), DestRoot));
		if (Test.TestNotNull(TEXT("B_ 사본"), ActorClass))
		{
			Test.AddInfo(FString::Printf(TEXT("[Spike] B_Spike parent=%s"), *GetPathNameSafe(ActorClass->GetSuperClass())));
			LogMeshTemplates(Test, ActorClass);
			if (UObject* ActorCDO = ActorClass->GetDefaultObject())
			{
				if (FBoolProperty* TeamProp = FindFProperty<FBoolProperty>(ActorClass, TEXT("ApplyTeamColorsToWeapon")))
				{
					Test.AddInfo(FString::Printf(TEXT("[Spike] B_Spike ApplyTeamColorsToWeapon=%d"), TeamProp->GetPropertyValue_InContainer(ActorCDO) ? 1 : 0));
				}
			}
		}

		USkeletalMesh* MeshCopy = LoadObject<USkeletalMesh>(nullptr, *FString::Printf(TEXT("%s/SK_Spike.SK_Spike"), DestRoot));
		if (Test.TestNotNull(TEXT("SK 사본"), MeshCopy))
		{
			const TArray<FSkeletalMaterial>& Materials = MeshCopy->GetMaterials();
			for (int32 i = 0; i < Materials.Num(); ++i)
			{
				Test.AddInfo(FString::Printf(TEXT("[Spike] SK_Spike Materials[%d] %s = %s"), i,
					*Materials[i].MaterialSlotName.ToString(), *GetPathNameSafe(Materials[i].MaterialInterface)));
			}
		}
	}
}

namespace LyraTunerWeaponCopySpike
{
	/** 복제 스파이크 본문(S1 수치 사슬, S6.5는 bAppearance로 외형 사슬 포함). */
	static bool RunCopySpike(FAutomationTestBase& Test, bool bAppearance)
	{
		const TMap<FString, FString> CopyMap = MakeCopyMap(bAppearance);
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();

		const bool bSccEnabled = ISourceControlModule::Get().IsEnabled();
		const bool bAutoAdd = GetDefault<UEditorLoadingSavingSettings>()->bSCCAutoAddNewFiles;
		Test.AddInfo(FString::Printf(TEXT("[Spike] SCC enabled=%d provider=%s bSCCAutoAddNewFiles=%d"),
			bSccEnabled ? 1 : 0, bSccEnabled ? *ISourceControlModule::Get().GetProvider().GetName().ToString() : TEXT("-"), bAutoAdd ? 1 : 0));

		// 이미 있으면 중단(덮어쓰기 확인 경로를 피함).
		TArray<FAssetData> Existing;
		Registry.GetAssetsByPath(FName(DestRoot), Existing, true);
		if (Existing.Num() > 0)
		{
			Test.AddError(FString::Printf(TEXT("%s에 이미 에셋 %d개 - WeaponCopyDelete 먼저"), DestRoot, Existing.Num()));
			return false;
		}

		for (const TPair<FString, FString>& Pair : CopyMap)
		{
			Test.AddInfo(FString::Printf(TEXT("[Spike] before src %s: %s"), *Pair.Key, *DescribeScc(Pair.Key)));
		}

		// 자동화 테스트 중엔 FApp::IsUnattended()가 true(App.cpp:278)라 AdvancedCopy 안의 PromptForCheckoutAndSave가
		// 저장 없이 취소되고(FileHelpers.cpp:4664) 뒤이은 MarkForAdd가 "파일 없음"으로 실패한다(1차 실행 확인).
		// 그래서 복사 중엔 자동 add를 끄고(메모리 값만, 끝나면 복원) 저장·add를 직접 한다.
		UEditorLoadingSavingSettings* LoadSaveSettings = GetMutableDefault<UEditorLoadingSavingSettings>();
		const bool bOldAutoAdd = LoadSaveSettings->bSCCAutoAddNewFiles;
		LoadSaveSettings->bSCCAutoAddNewFiles = false;
		IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
		const double StartSecs = FPlatformTime::Seconds();
		const bool bCopied = AssetTools.AdvancedCopyPackages(CopyMap, /*bForceAutosave*/ false, /*bCopyOverAllDestinationOverlaps*/ true);
		LoadSaveSettings->bSCCAutoAddNewFiles = bOldAutoAdd;
		Test.AddInfo(FString::Printf(TEXT("[Spike] AdvancedCopyPackages=%d (%.2fs)"), bCopied ? 1 : 0, FPlatformTime::Seconds() - StartSecs));
		Test.TestTrue(TEXT("AdvancedCopyPackages"), bCopied);

		// 상속 참조 재연결: 권총 GA는 GE_Damage를 부모 GA_Weapon_Fire(공유) 기본값에서 상속하므로(1차 실행 확인)
		// AdvancedCopy가 바꾸지 못한다. 사본 GA CDO에 사본 GE를 명시적으로 넣는다.
		{
			UClass* GAClass = LoadObject<UClass>(nullptr, *FString::Printf(TEXT("%s/GA_Weapon_Fire_Spike.GA_Weapon_Fire_Spike_C"), DestRoot));
			UClass* GEClass = LoadObject<UClass>(nullptr, *FString::Printf(TEXT("%s/GE_Damage_Spike.GE_Damage_Spike_C"), DestRoot));
			FClassProperty* GEProp = GAClass ? FindFProperty<FClassProperty>(GAClass, TEXT("GE_Damage")) : nullptr;
			if (Test.TestNotNull(TEXT("GA 사본"), GAClass) && Test.TestNotNull(TEXT("GE 사본"), GEClass) && Test.TestNotNull(TEXT("GE_Damage 프로퍼티"), GEProp))
			{
				UObject* CDO = GAClass->GetDefaultObject();
				const UObject* Before = GEProp->GetObjectPropertyValue_InContainer(CDO);
				CDO->Modify();
				GEProp->SetObjectPropertyValue_InContainer(CDO, GEClass);
				CDO->MarkPackageDirty();
				Test.AddInfo(FString::Printf(TEXT("[Spike] GE_Damage %s -> %s"), *GetPathNameSafe(Before), *GetPathNameSafe(GEProp->GetObjectPropertyValue_InContainer(CDO))));
			}
		}

		if (bAppearance)
		{
			ApplySpikeTint(Test);
		}

		// 직접 저장 -> add(MarkFileForAdd는 CL을 지정하지 않는다. 어느 CL로 가는지는 p4 opened로 확인).
		TArray<UPackage*> DestPackages;
		for (const TPair<FString, FString>& Pair : CopyMap)
		{
			if (UPackage* DestPkg = FindPackage(nullptr, *Pair.Value))
			{
				DestPackages.Add(DestPkg);
			}
		}
		Test.TestEqual(TEXT("사본 패키지 수"), DestPackages.Num(), CopyMap.Num());
		Test.TestTrue(TEXT("사본 저장"), UEditorLoadingAndSavingUtils::SavePackages(DestPackages, /*bOnlyDirty*/ false));
		TArray<FString> DestFiles;
		for (UPackage* DestPkg : DestPackages)
		{
			const FString File = USourceControlHelpers::PackageFilename(DestPkg);
			DestFiles.Add(File);
			Test.TestTrue(FString::Printf(TEXT("add %s"), *File), USourceControlHelpers::MarkFileForAdd(File, /*bSilent*/ true));
		}
		// 저장 직후엔 레지스트리 의존성이 아직 비어 있다(1차 실행 확인) -> 동기 재스캔.
		Registry.ScanFilesSynchronous(DestFiles, /*bForceRescan*/ true);

		// 복제 대상 원본 집합(사본이 이것을 참조하면 교체 실패).
		TSet<FName> CopiedSources;
		for (const TPair<FString, FString>& Pair : CopyMap)
		{
			CopiedSources.Add(FName(Pair.Key));
		}

		for (const TPair<FString, FString>& Pair : CopyMap)
		{
			const FString& Dest = Pair.Value;
			UPackage* DestPkg = FindPackage(nullptr, *Dest);
			const FString File = SourceControlHelpers::PackageFilename(Dest);
			Test.AddInfo(FString::Printf(TEXT("[Spike] dest %s: loaded=%d dirty=%d ondisk=%d %s"),
				*Dest, DestPkg ? 1 : 0, (DestPkg && DestPkg->IsDirty()) ? 1 : 0, IFileManager::Get().FileExists(*File) ? 1 : 0, *DescribeScc(Dest)));

			// AssetRegistry 의존성(디스크 기준이라 저장된 경우만 의미 있음).
			TArray<FName> Deps;
			Registry.GetDependencies(FName(Dest), Deps, UE::AssetRegistry::EDependencyCategory::Package);
			Deps.Sort(FNameLexicalLess());
			for (const FName Dep : Deps)
			{
				const FString DepStr = Dep.ToString();
				const TCHAR* Kind = CopiedSources.Contains(Dep) ? TEXT("ORIGINAL(복제 대상 원본!)")
					: DepStr.StartsWith(DestRoot) ? TEXT("copy")
					: TEXT("shared");
				Test.AddInfo(FString::Printf(TEXT("[Spike]   dep %s -> %s [%s]"), *Dest, *DepStr, Kind));
				Test.TestFalse(FString::Printf(TEXT("%s는 복제 대상 원본 %s를 참조하지 않음"), *Dest, *DepStr), CopiedSources.Contains(Dep));
			}
		}

		for (const TPair<FString, FString>& Pair : CopyMap)
		{
			UPackage* SrcPkg = FindPackage(nullptr, *Pair.Key);
			Test.AddInfo(FString::Printf(TEXT("[Spike] after src %s: dirty=%d %s"),
				*Pair.Key, (SrcPkg && SrcPkg->IsDirty()) ? 1 : 0, *DescribeScc(Pair.Key)));
			Test.TestFalse(FString::Printf(TEXT("원본 %s dirty 아님"), *Pair.Key), SrcPkg && SrcPkg->IsDirty());
		}

		if (bAppearance)
		{
			LogAppearanceChain(Test);
		}

		// 사본 아이템 정의 클래스 로드(플러그인 콘텐츠에서 /Game·ShooterCore 참조 로드 확인).
		const FString ItemPath = FString::Printf(TEXT("%s/ID_Spike.ID_Spike_C"), DestRoot);
		UClass* ItemClass = LoadObject<UClass>(nullptr, *ItemPath);
		Test.TestNotNull(TEXT("ID_Spike_C 로드"), ItemClass);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCopySpikeTest, "LyraTunerManual.Spike.WeaponCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerWeaponCopySpikeTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCopySpike::RunCopySpike(*this, /*bAppearance*/ false);
}

/** S6.5 스파이크: 수치 사슬 + 외형 사슬(B_·SK_·MI_) 9개 복제, MI 사본 색 변경, 외형 참조 로그. 정리는 WeaponCopyDelete. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponAppearanceSpikeTest, "LyraTunerManual.Spike.AppearanceCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerWeaponAppearanceSpikeTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCopySpike::RunCopySpike(*this, /*bAppearance*/ true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCopySpikePIETest, "LyraTunerManual.Spike.WeaponCopyPIE",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerWeaponCopySpikePIETest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCopySpike;

	// 권총 기본 조건에서 아이템만 사본으로 바꾼다. 비동기: 결과는 GetPIEVerificationResult(MCP)·CSV로 본다.
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeRunSpec(TEXT("Pistol"), 5, false);
	if (Spec.HasError())
	{
		AddError(Spec.GetError());
		return false;
	}
	FTunerPIERunSpec RunSpec = Spec.StealValue();
	RunSpec.ItemDefPath = FString::Printf(TEXT("%s/ID_Spike.ID_Spike_C"), DestRoot);
	TValueOrError<FString, FString> Started = LyraTuner::PIE::StartSpreadRun(RunSpec);
	if (Started.HasError())
	{
		AddError(Started.GetError());
		return false;
	}
	AddInfo(FString::Printf(TEXT("[Spike] PIE started, csv %s"), *Started.GetValue()));

	// 테스트가 끝나면 PIE도 끝나므로(1차 실행 확인) 실행이 끝날 때까지 기다린다(최대 120초).
	const double StartSecs = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, StartSecs]() -> bool
	{
		const FTunerPIERunResult Run = LyraTuner::PIE::GetLastRun();
		if (Run.State == ETunerPIERunState::Running && FPlatformTime::Seconds() - StartSecs < 120.0)
		{
			return false;
		}
		AddInfo(FString::Printf(TEXT("[Spike] PIE state=%d shots=%d msg=%s"), (int32)Run.State, Run.Summary.FireShotCount, *Run.Message));
		TestEqual(TEXT("사본 무기로 5발 사격"), Run.Summary.FireShotCount, 5);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCopySpikeDeleteTest, "LyraTunerManual.Spike.WeaponCopyDelete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerWeaponCopySpikeDeleteTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCopySpike;

	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(FName(DestRoot), Assets, true);

	TArray<UObject*> Objects;
	TArray<FString> Packages;
	for (const FAssetData& Asset : Assets)
	{
		Packages.Add(Asset.PackageName.ToString());
		if (UObject* Object = Asset.GetAsset())
		{
			Objects.Add(Object);
		}
	}
	for (const FString& Package : Packages)
	{
		AddInfo(FString::Printf(TEXT("[Spike] before delete %s: %s"), *Package, *DescribeScc(Package)));
	}

	const int32 Deleted = ObjectTools::DeleteObjects(Objects, /*bShowConfirmation*/ false, ObjectTools::EAllowCancelDuringDelete::CancelNotAllowed);
	AddInfo(FString::Printf(TEXT("[Spike] DeleteObjects %d/%d"), Deleted, Objects.Num()));
	TestEqual(TEXT("모두 삭제"), Deleted, Objects.Num());

	for (const FString& Package : Packages)
	{
		const FString File = SourceControlHelpers::PackageFilename(Package);
		AddInfo(FString::Printf(TEXT("[Spike] after delete %s: ondisk=%d %s"),
			*Package, IFileManager::Get().FileExists(*File) ? 1 : 0, *DescribeScc(Package)));
	}
	return true;
}

#endif

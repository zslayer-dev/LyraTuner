#include "Misc/AutomationTest.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "SourceControlHelpers.h"
#include "TunerCombatProfile.h"
#include "TunerRecoilSim.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponCreate.h"
#include "TunerWeaponPlan.h"
#include "UObject/Package.h"
#include "Materials/MaterialInstanceConstant.h"
#include "TunerWeaponValidate.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.6 S3: 무기 생성(CreateWeapon).
 * 자동 테스트(LyraTuner.Weapon.Create.*, GeneratedStats)는 쓰기 없음: 재검증·승인 거부 경로만.
 * 실제 생성은 수동 테스트(LyraTunerManual.Weapon.*)가 /LyraTuner/Generated/_Test/ 아래에 만들고 지운다.
 */
namespace LyraTunerWeaponCreateTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	static const TCHAR* TestRoot = TEXT("/LyraTuner/Generated/_Test");

	FTunerWeaponRecipe MakeRecipe(const TCHAR* Id)
	{
		FTunerWeaponRecipe R;
		R.NewWeaponId = Id;
		R.BaseWeapon = TEXT("Pistol");
		R.StatOverrides = { { TEXT("Pistol.Damage"), 30.0 }, { TEXT("Pistol.AimingSpreadMultiplier"), 0.3 }, { TEXT("Pistol.MagazineSize"), 6.0 } };
		R.Reason = TEXT("test");
		return R;
	}

	/** _Test 아래 계획. 실패하면 테스트 오류를 남기고 unset. */
	/** 전투 레시피 종류(v0.7 S6). RecoilOnly는 점사 값을 기반(0) 그대로 둔다 -> 단독 검증 범위 면제(리뷰 R2) 확인용. */
	enum class ECombatRecipe : uint8 { None, Full, RecoilOnly };

	TOptional<FTunerWeaponPlan> MakePlan(FAutomationTestBase& Test, const TCHAR* Id, const TCHAR* Tint = TEXT(""), ECombatRecipe Combat = ECombatRecipe::None)
	{
		FTunerWeaponPlanEnv Env;
		Env.DestRoot = TestRoot;
		FTunerWeaponRecipe Recipe = MakeRecipe(Id);
		Recipe.Tint = Tint;
		if (Combat == ECombatRecipe::Full)
		{
			// v0.7 S6: 반동 1.2 -> 1.5, 3점사(쿨다운 0.3)
			Recipe.Combat = { { TEXT("Pistol.RecoilVerticalKick"), 1.5 }, { TEXT("Pistol.BurstCount"), 3.0 }, { TEXT("Pistol.BurstCooldown"), 0.3 } };
		}
		else if (Combat == ECombatRecipe::RecoilOnly)
		{
			Recipe.Combat = { { TEXT("Pistol.RecoilVerticalKick"), 1.5 } };
		}
		TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe, Env);
		if (Plan.HasError())
		{
			Test.AddError(FString::Printf(TEXT("PlanWeapon %s failed: %s"), Id, *Plan.GetError()));
			return TOptional<FTunerWeaponPlan>();
		}
		return Plan.GetValue();
	}

	/** 실패를 기대하고 오류 문구에 Keyword가 있는지, 승인자가 불렸는지 본다. */
	void ExpectReject(FAutomationTestBase& Test, const TCHAR* What, const FGuid& PlanId, const FTunerWeaponCreateEnv& Env,
		const TCHAR* Keyword, bool bExpectApproverCalled = false, bool bApprove = true)
	{
		int32 Calls = 0;
		TValueOrError<FTunerWeaponCreateResult, FString> Result = LyraTuner::Weapon::CreateWeapon(PlanId,
			[&Calls, bApprove](const FTunerWeaponPlan&) { ++Calls; return bApprove; }, Env);
		if (Test.TestTrue(FString::Printf(TEXT("%s rejected"), What), Result.HasError()))
		{
			Test.TestTrue(FString::Printf(TEXT("%s error mentions '%s' (%s)"), What, Keyword, *Result.GetError()),
				Result.GetError().Contains(Keyword));
		}
		Test.TestEqual(FString::Printf(TEXT("%s approver calls"), What), Calls, bExpectApproverCalled ? 1 : 0);
	}

	/** 사본 SCC 상태, 메모리 에셋, 폴더, dirty 패키지, 레지스트리, 자동 add 설정. */
	FString Snapshot(const FTunerWeaponPlan& Plan)
	{
		TArray<FString> Lines;
		TArray<UPackage*> Dirty;
		FEditorFileUtils::GetDirtyPackages(Dirty);
		TArray<FString> DirtyNames;
		for (const UPackage* Package : Dirty)
		{
			DirtyNames.Add(Package->GetName());
		}
		DirtyNames.Sort();
		Lines.Add(FString::Printf(TEXT("dirty: %s"), *FString::Join(DirtyNames, TEXT(","))));

		FString Dir;
		Lines.Add(FString::Printf(TEXT("folder: %d"), FPackageName::TryConvertLongPackageNameToFilename(Plan.DestFolder, Dir) && IFileManager::Get().DirectoryExists(*Dir) ? 1 : 0));
		Lines.Add(FString::Printf(TEXT("stats: %d"), FTunerStatRegistry::GetAll().Num()));
		Lines.Add(FString::Printf(TEXT("autoadd: %d"), GetDefault<UEditorLoadingSavingSettings>()->bSCCAutoAddNewFiles ? 1 : 0));

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			for (const FString& Package : { Copy.SourcePackage, Copy.DestPackage })
			{
				UPackage* Loaded = FindPackage(nullptr, *Package);
				const UObject* Asset = Loaded ? Loaded->FindAssetInPackage() : nullptr;
				FString Scc = TEXT("scc off");
				if (ISourceControlModule::Get().IsEnabled())
				{
					FSourceControlStatePtr State = Provider.GetState(SourceControlHelpers::PackageFilename(Package), EStateCacheUsage::ForceUpdate);
					Scc = State.IsValid() ? FString::Printf(TEXT("added=%d checkedout=%d"), State->IsAdded() ? 1 : 0, State->IsCheckedOut() ? 1 : 0) : TEXT("none");
				}
				Lines.Add(FString::Printf(TEXT("%s asset=%d %s"), *Package, IsValid(Asset) ? 1 : 0, *Scc));
			}
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	/** 생성 폴더·파일·add·메모리 에셋·스탯 등록이 모두 없는지. */
	void ExpectNothingLeft(FAutomationTestBase& Test, const TCHAR* What, const FTunerWeaponPlan& Plan)
	{
		FString Dir;
		Test.TestFalse(FString::Printf(TEXT("%s: folder removed"), What),
			FPackageName::TryConvertLongPackageNameToFilename(Plan.DestFolder, Dir) && IFileManager::Get().DirectoryExists(*Dir));
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			const FString File = SourceControlHelpers::PackageFilename(Copy.DestPackage);
			Test.TestFalse(FString::Printf(TEXT("%s: no file %s"), What, *File), IFileManager::Get().FileExists(*File));
			UPackage* Loaded = FindPackage(nullptr, *Copy.DestPackage);
			Test.TestFalse(FString::Printf(TEXT("%s: no asset %s"), What, *Copy.DestPackage), Loaded && IsValid(Loaded->FindAssetInPackage()));
			if (ISourceControlModule::Get().IsEnabled())
			{
				FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(File, EStateCacheUsage::ForceUpdate);
				Test.TestFalse(FString::Printf(TEXT("%s: not added %s"), What, *File), State.IsValid() && State->IsAdded());
			}
		}
		for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
		{
			Test.TestNull(FString::Printf(TEXT("%s: stat unregistered %s"), What, *Change.NewStatId.ToString()), FTunerStatRegistry::Find(Change.NewStatId));
		}
		// S5: 시뮬·PIE 무기 표 등록도 해제됐는지.
		Test.TestFalse(FString::Printf(TEXT("%s: sim weapon unregistered"), What), LyraTuner::Spread::IsGeneratedWeapon(FName(*Plan.Recipe.NewWeaponId)));
	}

	/** 원본(복제 대상)이 dirty·체크아웃이 아닌지. */
	void ExpectOriginalsUntouched(FAutomationTestBase& Test, const TCHAR* What, const FTunerWeaponPlan& Plan)
	{
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			UPackage* Source = FindPackage(nullptr, *Copy.SourcePackage);
			Test.TestFalse(FString::Printf(TEXT("%s: original not dirty %s"), What, *Copy.SourcePackage), Source && Source->IsDirty());
			if (ISourceControlModule::Get().IsEnabled())
			{
				FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(
					SourceControlHelpers::PackageFilename(Copy.SourcePackage), EStateCacheUsage::ForceUpdate);
				Test.TestFalse(FString::Printf(TEXT("%s: original not checked out %s"), What, *Copy.SourcePackage), State.IsValid() && State->IsCheckedOut());
			}
		}
	}
}

// ---- 자동 테스트(쓰기 없음) ----

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateUnknownPlanTest, "LyraTuner.Weapon.Create.UnknownPlan", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateUnknownPlanTest::RunTest(const FString& Parameters)
{
	LyraTunerWeaponCreateTest::ExpectReject(*this, TEXT("Unknown plan"), FGuid::NewGuid(), FTunerWeaponCreateEnv(), TEXT("Unknown weapon plan"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateRejectedTest, "LyraTuner.Weapon.Create.Rejected", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateRejectedTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateRejected"));
	if (!Plan.IsSet())
	{
		return false;
	}
	const FString Before = Snapshot(*Plan);
	ExpectReject(*this, TEXT("Rejected"), Plan->PlanId, FTunerWeaponCreateEnv(), TEXT("rejected by the user"), /*bExpectApproverCalled*/ true, /*bApprove*/ false);
	const FString After = Snapshot(*Plan);
	TestEqual(TEXT("Nothing changed after rejection"), After, Before);
	ExpectNothingLeft(*this, TEXT("Rejected"), *Plan);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateNullApproverTest, "LyraTuner.Weapon.Create.NullApprover", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateNullApproverTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateNullApprover"));
	if (!Plan.IsSet())
	{
		return false;
	}
	TValueOrError<FTunerWeaponCreateResult, FString> Result = LyraTuner::Weapon::CreateWeapon(Plan->PlanId, LyraTuner::Weapon::FWeaponApprover(), FTunerWeaponCreateEnv());
	TestTrue(TEXT("No approver -> rejected"), Result.HasError() && Result.GetError().Contains(TEXT("rejected by the user")));
	ExpectNothingLeft(*this, TEXT("NullApprover"), *Plan);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateStaleFolderTest, "LyraTuner.Weapon.Create.StaleFolder", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateStaleFolderTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateStaleFolder"));
	if (!Plan.IsSet())
	{
		return false;
	}
	FTunerWeaponCreateEnv Env;
	Env.FolderExists = [](const FString&) { return true; };
	ExpectReject(*this, TEXT("Folder appeared after plan"), Plan->PlanId, Env, TEXT("Stale plan"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateStaleBaseValueTest, "LyraTuner.Weapon.Create.StaleBaseValue", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateStaleBaseValueTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateStaleValue"));
	if (!Plan.IsSet())
	{
		return false;
	}
	FTunerWeaponCreateEnv Env;
	Env.ReadBaseStat = [](FName StatId) -> TValueOrError<double, FString>
	{
		TValueOrError<double, FString> Real = LyraTuner::ReadStat(StatId);
		if (Real.HasError())
		{
			return MakeError(Real.StealError());
		}
		return MakeValue(StatId == FName(TEXT("Pistol.Damage")) ? Real.GetValue() + 1.0 : Real.GetValue());
	};
	ExpectReject(*this, TEXT("Base value changed"), Plan->PlanId, Env, TEXT("Stale plan: base value of Pistol.Damage"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateStaleBaseMissingTest, "LyraTuner.Weapon.Create.StaleBaseMissing", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateStaleBaseMissingTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateStaleBase"));
	if (!Plan.IsSet())
	{
		return false;
	}
	FTunerWeaponCreateEnv Env;
	Env.BasePackageExists = [](const FString& Package) { return !Package.EndsWith(TEXT("GE_Damage_Pistol")); };
	ExpectReject(*this, TEXT("Base asset missing"), Plan->PlanId, Env, TEXT("Stale plan: base asset missing"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateStaleAppearanceTest, "LyraTuner.Weapon.Create.StaleAppearanceMissing", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateStaleAppearanceTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	// 외형 복제 계획 뒤 외형 원본(B_Pistol)이 없어지면 대화상자 없이 거부(S6.5, plan-check R2).
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateStaleLook"), TEXT("#FF2020"));
	if (!Plan.IsSet())
	{
		return false;
	}
	TestTrue(TEXT("plan copies appearance"), Plan->bCopyAppearance);
	FTunerWeaponCreateEnv Env;
	Env.BasePackageExists = [](const FString& Package) { return !Package.EndsWith(TEXT("/B_Pistol")); };
	ExpectReject(*this, TEXT("Appearance asset missing"), Plan->PlanId, Env, TEXT("Stale plan: base asset missing"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateStalePIETest, "LyraTuner.Weapon.Create.StalePIE", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateStalePIETest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateInPIE"));
	if (!Plan.IsSet())
	{
		return false;
	}
	FTunerWeaponCreateEnv Env;
	Env.IsPIERunning = []() { return true; };
	ExpectReject(*this, TEXT("PIE running"), Plan->PlanId, Env, TEXT("Stop PIE"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateSccOffTest, "LyraTuner.Weapon.Create.SccOff", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateSccOffTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateSccOff"));
	if (!Plan.IsSet())
	{
		return false;
	}
	FTunerWeaponCreateEnv Env;
	Env.IsSourceControlReady = []() { return false; };
	ExpectReject(*this, TEXT("Revision control off"), Plan->PlanId, Env, TEXT("Revision control"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreatePlanConsumedTest, "LyraTuner.Weapon.Create.PlanConsumed", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreatePlanConsumedTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, TEXT("CreateConsumed"));
	if (!Plan.IsSet())
	{
		return false;
	}
	ExpectReject(*this, TEXT("First use rejected"), Plan->PlanId, FTunerWeaponCreateEnv(), TEXT("rejected by the user"), true, false);
	TestFalse(TEXT("Plan removed after use"), LyraTuner::Weapon::FindWeaponPlan(Plan->PlanId).IsSet());
	ExpectReject(*this, TEXT("Second use"), Plan->PlanId, FTunerWeaponCreateEnv(), TEXT("Unknown weapon plan"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponGeneratedStatsTest, "LyraTuner.Weapon.GeneratedStats", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponGeneratedStatsTest::RunTest(const FString& Parameters)
{
	const FString Id = TEXT("StatTestGun");
	const FString Folder = FString::Printf(TEXT("%s/%s"), LyraTunerWeaponCreateTest::TestRoot, *Id);
	ON_SCOPE_EXIT
	{
		FTunerStatRegistry::UnregisterGenerated(Id);
	};

	int32 BasePistolStats = 0;
	for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
	{
		// v0.7 반동 스탯(전투 프로필)은 무기 복제 세트 밖이라 세지 않는다(프로필 복제는 S6).
		if (Desc.StatId.ToString().StartsWith(TEXT("Pistol.")) && Desc.AccessorType != LyraTuner::Recoil::GetAccessorType())
		{
			++BasePistolStats;
		}
	}
	const int32 BaseCount = FTunerStatRegistry::GetAll().Num();

	const TArray<FTunerStatDesc> Descs = LyraTuner::Weapon::MakeGeneratedStatDescs(TEXT("Pistol"), Id, Folder);
	TestEqual(TEXT("All pistol stats live in the copy set"), Descs.Num(), BasePistolStats);
	const FTunerStatDesc* Damage = Descs.FindByPredicate([](const FTunerStatDesc& D) { return D.StatId == FName(TEXT("StatTestGun.Damage")); });
	const FTunerStatDesc* BaseDamage = FTunerStatRegistry::Find(TEXT("Pistol.Damage"));
	if (TestNotNull(TEXT("Damage desc"), Damage) && TestNotNull(TEXT("Base damage desc"), BaseDamage))
	{
		TestEqual(TEXT("Damage path"), Damage->ObjectPath, Folder + TEXT("/GE_Damage_StatTestGun.GE_Damage_StatTestGun_C"));
		TestEqual(TEXT("Same property"), Damage->PropertyPath, BaseDamage->PropertyPath);
		TestEqual(TEXT("Same min"), Damage->Min, BaseDamage->Min);
		TestEqual(TEXT("Same max"), Damage->Max, BaseDamage->Max);
	}
	const FTunerStatDesc* Magazine = Descs.FindByPredicate([](const FTunerStatDesc& D) { return D.StatId == FName(TEXT("StatTestGun.MagazineSize")); });
	if (TestNotNull(TEXT("Magazine desc"), Magazine))
	{
		TestEqual(TEXT("Magazine path"), Magazine->ObjectPath, Folder + TEXT("/ID_StatTestGun.ID_StatTestGun_C"));
	}
	TestEqual(TEXT("Unknown base -> none"), LyraTuner::Weapon::MakeGeneratedStatDescs(TEXT("Shotgun"), Id, Folder).Num(), 0);

	TestEqual(TEXT("Registered"), FTunerStatRegistry::RegisterGenerated(Descs), Descs.Num());
	TestNotNull(TEXT("Find generated"), FTunerStatRegistry::Find(TEXT("StatTestGun.Damage")));
	TestTrue(TEXT("IsGenerated"), FTunerStatRegistry::IsGenerated(TEXT("StatTestGun.Damage")));
	TestFalse(TEXT("Base is not generated"), FTunerStatRegistry::IsGenerated(TEXT("Pistol.Damage")));
	TestTrue(TEXT("Registered id is taken"), LyraTuner::Weapon::CheckWeaponId(Id).HasError());
	TestEqual(TEXT("Re-register replaces"), FTunerStatRegistry::RegisterGenerated(Descs), Descs.Num());
	TestEqual(TEXT("No duplicates"), FTunerStatRegistry::GetAll().Num(), BaseCount + Descs.Num());

	TArray<FTunerStatDesc> Clash;
	Clash.Add(*FTunerStatRegistry::Find(TEXT("Pistol.Damage")));
	TestEqual(TEXT("Base stat id cannot be registered as generated"), FTunerStatRegistry::RegisterGenerated(Clash), 0);

	TestEqual(TEXT("Unregister base prefix removes nothing"), FTunerStatRegistry::UnregisterGenerated(TEXT("Pistol")), 0);
	TestEqual(TEXT("Unregistered"), FTunerStatRegistry::UnregisterGenerated(Id), Descs.Num());
	TestNull(TEXT("Gone"), FTunerStatRegistry::Find(TEXT("StatTestGun.Damage")));
	TestEqual(TEXT("Back to base count"), FTunerStatRegistry::GetAll().Num(), BaseCount);
	return true;
}

// ---- 수동 테스트(에셋 저장·p4 add 후 삭제, _Test 아래) ----

namespace LyraTunerWeaponCreateTest
{
	/** 생성 왕복(저장·add·확인·삭제). Tint가 있으면 외형까지(S6.5). */
	bool RunRoundTrip(FAutomationTestBase& Test, const TCHAR* Id, const TCHAR* Tint, ECombatRecipe Combat = ECombatRecipe::None)
	{
		TOptional<FTunerWeaponPlan> Plan = MakePlan(Test, Id, Tint, Combat);
		if (!Plan.IsSet())
		{
			return false;
		}
		const bool bAutoAddBefore = GetDefault<UEditorLoadingSavingSettings>()->bSCCAutoAddNewFiles;
		ExpectOriginalsUntouched(Test, TEXT("before"), *Plan);

		TValueOrError<FTunerWeaponCreateResult, FString> Created = LyraTuner::Weapon::CreateWeapon(Plan->PlanId,
			[](const FTunerWeaponPlan&) { return true; }, FTunerWeaponCreateEnv());
		Test.TestEqual(TEXT("Auto add setting restored"), GetDefault<UEditorLoadingSavingSettings>()->bSCCAutoAddNewFiles, bAutoAddBefore);
		if (!Test.TestTrue(FString::Printf(TEXT("Created (%s)"), Created.HasError() ? *Created.GetError() : TEXT("ok")), Created.HasValue()))
		{
			return false;
		}
		const FTunerWeaponCreateResult& Result = Created.GetValue();
		Test.AddInfo(Result.Markdown);

		// 파일 6개, p4 add
		Test.TestEqual(TEXT("Files"), Result.Files.Num(), Plan->Copies.Num());
		for (const FString& File : Result.Files)
		{
			Test.TestTrue(FString::Printf(TEXT("On disk %s"), *File), IFileManager::Get().FileExists(*File));
			FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(File, EStateCacheUsage::ForceUpdate);
			Test.TestTrue(FString::Printf(TEXT("Opened for add %s"), *File), State.IsValid() && State->IsAdded());
		}

		// 수치 = 레시피
		for (const FTunerWeaponStatChange& Change : Plan->StatChanges)
		{
			TValueOrError<double, FString> Read = LyraTuner::ReadStat(Change.NewStatId);
			Test.TestTrue(FString::Printf(TEXT("%s = %g"), *Change.NewStatId.ToString(), Change.NewValue),
				Read.HasValue() && FMath::IsNearlyEqual(Read.GetValue(), Change.NewValue, 1e-6));
		}

		// 상속 재연결(CDO 실효값) + 디스크 의존성에 복제 대상 원본 없음
		const FTunerWeaponCopyEntry* GA = Plan->Copies.FindByPredicate([](const FTunerWeaponCopyEntry& C) { return C.Role == FName(TEXT("FireAbility")); });
		const FTunerWeaponCopyEntry* GE = Plan->Copies.FindByPredicate([](const FTunerWeaponCopyEntry& C) { return C.Role == FName(TEXT("DamageEffect")); });
		if (Test.TestNotNull(TEXT("GA entry"), GA) && Test.TestNotNull(TEXT("GE entry"), GE))
		{
			UBlueprint* GABP = Cast<UBlueprint>(FindPackage(nullptr, *GA->DestPackage)->FindAssetInPackage());
			UBlueprint* GEBP = Cast<UBlueprint>(FindPackage(nullptr, *GE->DestPackage)->FindAssetInPackage());
			FClassProperty* Property = GABP ? FindFProperty<FClassProperty>(GABP->GeneratedClass, TEXT("GE_Damage")) : nullptr;
			if (Test.TestNotNull(TEXT("GE_Damage property"), Property) && Test.TestNotNull(TEXT("GE copy"), GEBP))
			{
				Test.TestEqual(TEXT("GA copy uses GE copy"), Property->GetObjectPropertyValue_InContainer(GABP->GeneratedClass->GetDefaultObject()),
					static_cast<UObject*>(GEBP->GeneratedClass.Get()));
			}
		}
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		for (const FTunerWeaponCopyEntry& Copy : Plan->Copies)
		{
			TArray<FName> Deps;
			Registry.GetDependencies(FName(*Copy.DestPackage), Deps, UE::AssetRegistry::EDependencyCategory::Package);
			for (const FTunerWeaponCopyEntry& Other : Plan->Copies)
			{
				Test.TestFalse(FString::Printf(TEXT("%s does not reference original %s"), *Copy.DestPackage, *Other.SourcePackage),
					Deps.Contains(FName(*Other.SourcePackage)));
			}
		}
		// 외형 복제(S6.5): MI 색 = 계획, 검증기 통과(레시피·색 기대값)
		if (Plan->bCopyAppearance)
		{
			const FTunerWeaponCopyEntry* MI = Plan->Copies.FindByPredicate([](const FTunerWeaponCopyEntry& C) { return C.Role == FName(TEXT("Material")); });
			UMaterialInstanceConstant* Material = MI ? Cast<UMaterialInstanceConstant>(FindPackage(nullptr, *MI->DestPackage)->FindAssetInPackage()) : nullptr;
			FLinearColor Value;
			Test.TestTrue(TEXT("MI copy tint"), Material && Material->GetVectorParameterValue(FHashedMaterialParameterInfo(Plan->TintParameter), Value, true)
				&& Value.Equals(Plan->TintColor, 1e-3f));
			TValueOrError<FTunerWeaponValidation, FString> Validation = LyraTuner::Weapon::ValidateWeapon(Result.WeaponId,
				Plan->Recipe.StatOverrides, TestRoot, Plan->Recipe.Tint);
			if (Test.TestTrue(TEXT("Validate"), Validation.HasValue()))
			{
				Test.AddInfo(Validation.GetValue().Markdown);
				Test.TestTrue(TEXT("Validation passes (appearance)"), Validation.GetValue().bPassed);
			}
		}
		// 전투 프로필(v0.7 S6): 사본이 사본 무기 인스턴스를 가리킴, 반동 시뮬이 생성 무기 프로필을 찾음, 검증기 7규칙 통과
		if (Plan->bCopyCombat)
		{
			const FTunerWeaponCopyEntry* CP = Plan->Copies.FindByPredicate(
				[](const FTunerWeaponCopyEntry& C) { return C.Role == LyraTuner::Weapon::CombatProfileRole; });
			const UTunerCombatProfile* Profile = CP ? Cast<UTunerCombatProfile>(FindPackage(nullptr, *CP->DestPackage)->FindAssetInPackage()) : nullptr;
			if (Test.TestNotNull(TEXT("CP copy"), Profile))
			{
				Test.TestEqual(TEXT("CP copy -> copy instance class"), Profile->WeaponInstanceClass.ToSoftObjectPath().ToString(), Plan->CombatInstanceClassPath);
			}
			TValueOrError<FString, FString> Found = LyraTuner::Recoil::FindProfileForWeapon(FName(Id));
			Test.TestTrue(FString::Printf(TEXT("recoil sim finds CP copy (%s)"), Found.HasError() ? *Found.GetError() : *Found.GetValue()),
				Found.HasValue() && CP && Found.GetValue().StartsWith(CP->DestPackage));
			TArray<FTunerStatOverride> Expected = Plan->Recipe.StatOverrides;
			Expected.Append(Plan->Recipe.Combat);
			TValueOrError<FTunerWeaponValidation, FString> Validation = LyraTuner::Weapon::ValidateWeapon(Result.WeaponId, Expected, TestRoot, Plan->Recipe.Tint);
			if (Test.TestTrue(TEXT("Validate (combat)"), Validation.HasValue()))
			{
				Test.AddInfo(Validation.GetValue().Markdown);
				Test.TestTrue(TEXT("Validation passes (combat)"), Validation.GetValue().bPassed);
				Test.TestEqual(TEXT("7 rules"), Validation.GetValue().Rules.Num(), 7);
			}
			// 기대값 없는 단독 검증(MCP ValidateWeapon과 같은 경로, 리뷰 R2): 기반 그대로 복제한 범위 밖 값(쿨다운 0)도 통과
			TValueOrError<FTunerWeaponValidation, FString> Alone = LyraTuner::Weapon::ValidateWeapon(Result.WeaponId, TArray<FTunerStatOverride>(), TestRoot);
			if (Test.TestTrue(TEXT("Validate alone"), Alone.HasValue()))
			{
				Test.TestTrue(FString::Printf(TEXT("Validation alone passes\n%s"), *Alone.GetValue().Markdown), Alone.GetValue().bPassed);
			}
		}
		ExpectOriginalsUntouched(Test, TEXT("after create"), *Plan);

		// 정리
		TValueOrError<void, FString> Deleted = LyraTuner::Weapon::DeleteGeneratedWeapon(Result.WeaponId, Result.DestFolder, Result.Packages);
		Test.TestTrue(FString::Printf(TEXT("Deleted (%s)"), Deleted.HasError() ? *Deleted.GetError() : TEXT("ok")), Deleted.HasValue());
		ExpectNothingLeft(Test, TEXT("after delete"), *Plan);
		ExpectOriginalsUntouched(Test, TEXT("after delete"), *Plan);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateRoundTripTest, "LyraTunerManual.Weapon.CreateRoundTrip", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateRoundTripTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCreateTest::RunRoundTrip(*this, TEXT("RoundTrip"), TEXT(""));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateRoundTripTintTest, "LyraTunerManual.Weapon.CreateRoundTripTint", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateRoundTripTintTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCreateTest::RunRoundTrip(*this, TEXT("RoundTripLook"), TEXT("#FF2020"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateRoundTripCombatTest, "LyraTunerManual.Weapon.CreateRoundTripCombat", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateRoundTripCombatTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCreateTest::RunRoundTrip(*this, TEXT("RoundTripCombat"), TEXT(""), LyraTunerWeaponCreateTest::ECombatRecipe::Full);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateRoundTripRecoilOnlyTest, "LyraTunerManual.Weapon.CreateRoundTripRecoilOnly", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateRoundTripRecoilOnlyTest::RunTest(const FString& Parameters)
{
	return LyraTunerWeaponCreateTest::RunRoundTrip(*this, TEXT("RoundTripRecoil"), TEXT(""), LyraTunerWeaponCreateTest::ECombatRecipe::RecoilOnly);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponCreateFailureInjectionTest, "LyraTunerManual.Weapon.CreateFailureInjection", LyraTunerWeaponCreateTest::Flags)

bool FTunerWeaponCreateFailureInjectionTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponCreateTest;
	struct FCase
	{
		const TCHAR* Id;
		ETunerWeaponCreateStage Stage;
		const TCHAR* Keyword;
	};
	const FCase Cases[] =
	{
		{ TEXT("FailDuringCopy"), ETunerWeaponCreateStage::DuringCopy, TEXT("at copy") },
		{ TEXT("FailAfterCopy"), ETunerWeaponCreateStage::AfterCopy, TEXT("at after copy") },
		{ TEXT("FailAfterStats"), ETunerWeaponCreateStage::AfterStats, TEXT("at after stats") },
		{ TEXT("FailAfterAdd"), ETunerWeaponCreateStage::AfterAdd, TEXT("at after add") },
		{ TEXT("FailAtVerify"), ETunerWeaponCreateStage::AtVerify, TEXT("at verify") },
		{ TEXT("FailLookAfterAdd"), ETunerWeaponCreateStage::AfterAdd, TEXT("at after add") },
		{ TEXT("FailCombatAfterProfile"), ETunerWeaponCreateStage::AfterCombatProfile, TEXT("at combat profile") },
		{ TEXT("FailCombatAfterAdd"), ETunerWeaponCreateStage::AfterAdd, TEXT("at after add") },
	};
	for (const FCase& Case : Cases)
	{
		// "FailLook*"는 외형 복제 포함(S6.5): 9개 모두 정리되는지.
		const bool bLook = FString(Case.Id).StartsWith(TEXT("FailLook"));
		// "FailCombat*"는 전투 프로필 복제 포함(v0.7 S6): CP 사본도 정리되는지.
		const bool bCombat = FString(Case.Id).StartsWith(TEXT("FailCombat"));
		TOptional<FTunerWeaponPlan> Plan = MakePlan(*this, Case.Id, bLook ? TEXT("#FF2020") : TEXT(""), bCombat ? ECombatRecipe::Full : ECombatRecipe::None);
		if (!Plan.IsSet())
		{
			continue;
		}
		FTunerWeaponCreateEnv Env;
		Env.FailAt = Case.Stage;
		TValueOrError<FTunerWeaponCreateResult, FString> Result = LyraTuner::Weapon::CreateWeapon(Plan->PlanId,
			[](const FTunerWeaponPlan&) { return true; }, Env);
		if (TestTrue(FString::Printf(TEXT("%s failed"), Case.Id), Result.HasError()))
		{
			AddInfo(Result.GetError());
			TestTrue(FString::Printf(TEXT("%s error mentions '%s'"), Case.Id, Case.Keyword), Result.GetError().Contains(Case.Keyword));
			TestFalse(FString::Printf(TEXT("%s cleanup complete"), Case.Id), Result.GetError().Contains(TEXT("cleanup left")));
		}
		ExpectNothingLeft(*this, Case.Id, *Plan);
		ExpectOriginalsUntouched(*this, Case.Id, *Plan);
	}
	return true;
}

#endif

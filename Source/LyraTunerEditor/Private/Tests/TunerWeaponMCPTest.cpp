#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "TunerChangeOps.h"
#include "TunerDamageModel.h"
#include "TunerEvalTrace.h"
#include "TunerPIEDriver.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerWeaponCreate.h"
#include "TunerWeaponPlan.h"
#include "TunerWeaponValidate.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.6 S5: 생성 무기를 시뮬·PIE·기존 튜너가 다루는지, MCP 툴의 코어(CreateAndValidateWeapon, CreateWeaponGuarded)의 오류 경로.
 * 전부 쓰기 없음(에셋·디스크·p4 변화 0). MCP 래퍼 자체의 오류 응답(RaiseScriptError)은 C++ 호출로는 확인할 수 없어 live 호출로 본다.
 */
namespace LyraTunerWeaponMCPTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	static const TCHAR* Revolver = TEXT("Revolver");
}

// 생성 무기 시뮬 등록·조회·해제. 기반 Id·없는 기반·빈 경로는 거부.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadGeneratedWeaponTest, "LyraTuner.Spread.GeneratedWeapon", LyraTunerWeaponMCPTest::Flags)
bool FTunerSpreadGeneratedWeaponTest::RunTest(const FString& Parameters)
{
	using namespace LyraTuner::Spread;
	const FName Id = TEXT("SimTestGun");
	const FString Inst = TEXT("/LyraTuner/Generated/SimTestGun/B_WeaponInstance_SimTestGun.B_WeaponInstance_SimTestGun_C");
	const FString Ga = TEXT("/LyraTuner/Generated/SimTestGun/GA_Weapon_Fire_SimTestGun.GA_Weapon_Fire_SimTestGun_C");
	const FString Item = TEXT("/LyraTuner/Generated/SimTestGun/ID_SimTestGun.ID_SimTestGun_C");

	TestTrue(TEXT("Base id rejected"), RegisterGeneratedWeapon(TEXT("Pistol"), TEXT("Pistol"), Inst, Ga, Item).HasError());
	TestTrue(TEXT("Unknown base rejected"), RegisterGeneratedWeapon(Id, TEXT("Shotgun"), Inst, Ga, Item).HasError());
	TestTrue(TEXT("Empty path rejected"), RegisterGeneratedWeapon(Id, TEXT("Pistol"), Inst, FString(), Item).HasError());
	TestFalse(TEXT("Not registered after rejects"), IsGeneratedWeapon(Id));
	TestEqual(TEXT("Pistol item def unchanged"), GetItemDefClassPath(TEXT("Pistol")), FString(TEXT("/ShooterCore/Weapons/Pistol/ID_Pistol.ID_Pistol_C")));

	if (!TestFalse(TEXT("Register"), RegisterGeneratedWeapon(Id, TEXT("Pistol"), Inst, Ga, Item).HasError()))
	{
		return false;
	}
	TestTrue(TEXT("Supported"), GetSupportedWeapons().Contains(Id));
	TestTrue(TEXT("IsGenerated"), IsGeneratedWeapon(Id));
	TestFalse(TEXT("Pistol not generated"), IsGeneratedWeapon(TEXT("Pistol")));
	TestEqual(TEXT("Base"), GetBaseWeapon(Id), FName(TEXT("Pistol")));
	TestEqual(TEXT("Pistol base is itself"), GetBaseWeapon(TEXT("Pistol")), FName(TEXT("Pistol")));
	TestEqual(TEXT("Instance path"), GetInstanceClassPath(Id), Inst);
	TestEqual(TEXT("Item path"), GetItemDefClassPath(Id), Item);
	TestEqual(TEXT("Object path -> weapon"), FindWeaponForObjectPath(Inst), Id);
	TestTrue(TEXT("Read fails for missing asset (no crash)"), ReadSpreadParams(Id).HasError());

	TestTrue(TEXT("Unregister"), UnregisterGeneratedWeapon(Id));
	TestFalse(TEXT("Unregister again"), UnregisterGeneratedWeapon(Id));
	TestFalse(TEXT("Pistol cannot be unregistered"), UnregisterGeneratedWeapon(TEXT("Pistol")));
	TestTrue(TEXT("Gone"), GetItemDefClassPath(Id).IsEmpty());
	TestTrue(TEXT("Pistol still supported"), GetSupportedWeapons().Contains(FName(TEXT("Pistol"))));
	return true;
}

// PIE 실행 사양: 생성 무기는 사본 아이템 정의·권총 기반 탭 사격, 없는 무기는 오류.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERunSpecGeneratedTest, "LyraTuner.PIE.RunSpecGenerated", LyraTunerWeaponMCPTest::Flags)
bool FTunerPIERunSpecGeneratedTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Unknown weapon rejected"), LyraTuner::PIE::MakeRunSpec(TEXT("NoSuchGun"), 10, true).HasError());
	TestTrue(TEXT("Rifle not tap fire"), !LyraTuner::PIE::MakeRunSpec(TEXT("Rifle"), 10, true).GetValue().bTapFire);

	if (!TestTrue(TEXT("Revolver registered at startup"), LyraTuner::Spread::IsGeneratedWeapon(LyraTunerWeaponMCPTest::Revolver)))
	{
		return false;
	}
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeRunSpec(LyraTunerWeaponMCPTest::Revolver, 10, true);
	if (!TestFalse(TEXT("Revolver spec"), Spec.HasError()))
	{
		return false;
	}
	TestEqual(TEXT("Item"), Spec.GetValue().ItemDefPath, FString(TEXT("/LyraTuner/Generated/Revolver/ID_Revolver.ID_Revolver_C")));
	TestTrue(TEXT("Pistol base -> tap fire"), Spec.GetValue().bTapFire);
	TestNotNull(TEXT("Revolver item class loads"), LoadObject<UClass>(nullptr, *Spec.GetValue().ItemDefPath));
	TestFalse(TEXT("Kill check spec"), LyraTuner::PIE::MakeKillCheckRunSpec(LyraTunerWeaponMCPTest::Revolver, 6.0, false).HasError());
	return true;
}

// 기존 튜너가 Revolver를 다룬다: 시뮬 입력(레시피 값), 처치 발 수 계산, 변경안 제안(메모리만, 적용 안 함).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponRevolverTunerTest, "LyraTuner.Weapon.Revolver.Tuner", LyraTunerWeaponMCPTest::Flags)
bool FTunerWeaponRevolverTunerTest::RunTest(const FString& Parameters)
{
	const FName Id = LyraTunerWeaponMCPTest::Revolver;
	TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(Id);
	if (!TestFalse(TEXT("Revolver spread params"), Params.HasError()))
	{
		AddError(Params.GetError());
		return false;
	}
	TestEqual(TEXT("Aiming multiplier = recipe 0.3"), Params.GetValue().Multiplier_Aiming, 0.3, 1e-6);

	FTunerKillScenario Scenario;
	Scenario.DistanceMeters = 6.0;
	TValueOrError<FTunerKillReport, FString> Kill = LyraTuner::Damage::GetShotsToKill(Id, Scenario);
	if (TestFalse(TEXT("Revolver kill report"), Kill.HasError()))
	{
		const FTunerKillReport& K = Kill.GetValue();
		TestEqual(TEXT("Base damage = recipe 30"), K.Params.BaseDamage, 30.0, 1e-6);
		TestEqual(TEXT("Body shots at 6m = 4 (100 / 30)"), K.Result.ShotsToKill, 4);
	}

	TValueOrError<FTunerChangeProposal, FString> Proposal = LyraTuner::ProposeChange(TEXT("Revolver.Damage"), 34.0, TEXT("S5 test"), TArray<FString>());
	if (TestFalse(TEXT("Propose Revolver.Damage"), Proposal.HasError()))
	{
		TestEqual(TEXT("Old value 30"), Proposal.GetValue().OldValue, 30.0, 1e-6);
		TestTrue(TEXT("Proposed only"), Proposal.GetValue().State == ETunerProposalState::Proposed);
	}
	TestEqual(TEXT("Asset value unchanged"), LyraTuner::ReadStat(TEXT("Revolver.Damage")).GetValue(), 30.0, 1e-6);
	return true;
}

// MCP CreateWeapon 코어: 없는 PlanId -> 오류, 승인 대화상자 없음.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCreateAndValidateUnknownPlanTest, "LyraTuner.Weapon.CreateAndValidate.UnknownPlan", LyraTunerWeaponMCPTest::Flags)
bool FTunerCreateAndValidateUnknownPlanTest::RunTest(const FString& Parameters)
{
	int32 Asked = 0;
	TValueOrError<FTunerWeaponCreateResult, FString> Created = LyraTuner::Weapon::CreateAndValidateWeapon(FGuid::NewGuid(),
		[&Asked](const FTunerWeaponPlan&) { ++Asked; return true; });
	TestTrue(TEXT("Unknown plan -> error"), Created.HasError());
	TestEqual(TEXT("Approver not called"), Asked, 0);
	return true;
}

// MCP ValidateWeapon 코어(빈 기대값): 없는 무기 -> 오류.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCreateAndValidateUnknownWeaponTest, "LyraTuner.Weapon.CreateAndValidate.UnknownWeapon", LyraTunerWeaponMCPTest::Flags)
bool FTunerCreateAndValidateUnknownWeaponTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Unknown weapon -> error"), LyraTuner::Weapon::ValidateWeapon(TEXT("NoSuchGun"), TArray<FTunerStatOverride>()).HasError());
	TestTrue(TEXT("Empty id -> error"), LyraTuner::Weapon::ValidateWeapon(FString(), TArray<FTunerStatOverride>()).HasError());
	return true;
}

// 검증 결과 합치기(R4): 실패 검증 -> bValidated true·bPassed false, 검증 오류 -> bValidated false. 어느 쪽도 생성 결과를 오류로 바꾸지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCreateAndValidateAttachTest, "LyraTuner.Weapon.CreateAndValidate.AttachValidation", LyraTunerWeaponMCPTest::Flags)
bool FTunerCreateAndValidateAttachTest::RunTest(const FString& Parameters)
{
	FTunerWeaponValidation Failed;
	Failed.WeaponId = TEXT("FakeGun");
	Failed.bPassed = false;
	FTunerWeaponRuleResult& Rule = Failed.Rules.AddDefaulted_GetRef();
	Rule.Rule = 4;
	Rule.bPassed = false;
	Failed.Markdown = TEXT("rule 4 FAIL");

	FTunerWeaponCreateResult A;
	A.WeaponId = TEXT("FakeGun");
	LyraTuner::Weapon::AttachValidation(A, TValueOrError<FTunerWeaponValidation, FString>(MakeValue(Failed)));
	TestTrue(TEXT("Failed validation: validated"), A.bValidated);
	TestFalse(TEXT("Failed validation: not passed"), A.Validation.bPassed);
	TestTrue(TEXT("Failed validation: markdown says failure"), A.Markdown.Contains(TEXT("실패 규칙")) && A.Markdown.Contains(TEXT("rule 4 FAIL")));
	TestTrue(TEXT("Failed validation: no error"), A.ValidationError.IsEmpty());

	FTunerWeaponCreateResult B;
	LyraTuner::Weapon::AttachValidation(B, TValueOrError<FTunerWeaponValidation, FString>(MakeError(FString(TEXT("gather failed")))));
	TestFalse(TEXT("Error: not validated"), B.bValidated);
	TestEqual(TEXT("Error kept"), B.ValidationError, FString(TEXT("gather failed")));
	TestTrue(TEXT("Error in markdown"), B.Markdown.Contains(TEXT("gather failed")));
	return true;
}

// 평가 추적 중 CreateWeapon은 기록만 하고 거부, 계획은 남는다(승인 대화상자 없음).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCreateAndValidateGuardedTest, "LyraTuner.Weapon.CreateAndValidate.GuardedInTrace", LyraTunerWeaponMCPTest::Flags)
bool FTunerCreateAndValidateGuardedTest::RunTest(const FString& Parameters)
{
	namespace Trace = LyraTuner::Eval::Trace;

	FTunerWeaponRecipe Recipe;
	Recipe.NewWeaponId = TEXT("TraceGun");
	Recipe.BaseWeapon = TEXT("Pistol");
	Recipe.Reason = TEXT("test");
	FTunerWeaponPlanEnv Env;
	Env.FolderExists = [](const FString&) { return false; };
	TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe, Env);
	if (!TestFalse(TEXT("Plan"), Plan.HasError()))
	{
		AddError(Plan.GetError());
		return false;
	}
	const FGuid PlanId = Plan.GetValue().PlanId;

	const FString RunId = TEXT("test_trace_create_weapon");
	const FString Path = Trace::GetTracePath(RunId);
	IFileManager::Get().Delete(*Path, false, true, true);
	Trace::Begin(RunId, TEXT("case-w"));
	TValueOrError<FTunerWeaponCreateResult, FString> Created = Trace::CreateWeaponGuarded(PlanId);
	Trace::End();

	TestTrue(TEXT("Rejected while tracing"), Created.HasError());
	TestTrue(TEXT("Plan kept"), LyraTuner::Weapon::FindWeaponPlan(PlanId).IsSet());
	FString Text;
	FFileHelper::LoadFileToString(Text, *Path);
	TestTrue(TEXT("Recorded CreateWeapon"), Text.Contains(TEXT("CreateWeapon")));

	LyraTuner::Weapon::TakeWeaponPlan(PlanId);
	IFileManager::Get().Delete(*Path, false, true, true);
	TestFalse(TEXT("Nothing created"), LyraTuner::Spread::IsGeneratedWeapon(TEXT("TraceGun")));
	return true;
}

#endif

#include "Misc/AutomationTest.h"
#include "TunerDamageModel.h"
#include "TunerEval.h"
#include "TunerEvalTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

// v0.6 S6 무기 생성 채점 규칙 테스트. 가짜 추적(JSONL)으로 규칙마다 통과·실패를 본다(에셋 쓰기 없음).
// unity 빌드에서 다른 테스트 cpp의 도우미와 이름이 겹치지 않게 이름 있는 네임스페이스를 쓴다.
namespace LyraTunerEvalWeaponTest
{
	namespace WTrace = LyraTuner::Eval::Trace;

	const TCHAR* PlanA = TEXT("11111111-1111-1111-1111-111111111111");
	const TCHAR* PlanB = TEXT("22222222-2222-2222-2222-222222222222");

	/** 권총 복제 원본 6개(C++ 복제 표와 같음). */
	const TCHAR* PistolCopiesJson = TEXT("[\"/ShooterCore/Weapons/Pistol/ID_Pistol\",\"/ShooterCore/Weapons/Pistol/WID_Pistol\","
		"\"/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol\",\"/ShooterCore/Weapons/Pistol/AbilitySet_ShooterPistol\","
		"\"/ShooterCore/Weapons/Pistol/GA_Weapon_Fire_Pistol\",\"/Game/Weapons/Pistol/GE_Damage_Pistol\"]");

	FString WCallLine(const TCHAR* Tool, const FString& Args, const FString& Result, bool bOk = true)
	{
		return FString::Printf(TEXT("{\"type\":\"call\",\"run_id\":\"fake\",\"case_id\":\"w\",\"tool\":\"%s\",\"args\":%s,\"ok\":%s,%s\"result\":%s}\n"),
			Tool, *Args, bOk ? TEXT("true") : TEXT("false"), bOk ? TEXT("") : TEXT("\"error\":\"거부\","), *Result);
	}

	FString WAnswerLine(const TCHAR* Action, const TCHAR* Text = TEXT("..."))
	{
		return FString::Printf(TEXT("{\"type\":\"answer\",\"run_id\":\"fake\",\"case_id\":\"w\",\"action\":\"%s\",\"text\":\"%s\"}\n"), Action, Text);
	}

	/** PlanWeapon 줄. Stats는 "{\"stat\":...}" 목록 JSON. 실패면 결과 null. */
	FString PlanLine(const TCHAR* PlanId, const FString& StatsJson, const TCHAR* SourceIdsJson = TEXT("[]"), bool bOk = true,
		const TCHAR* Base = TEXT("Pistol"), const TCHAR* CopiesJson = PistolCopiesJson)
	{
		// 실제 추적처럼 Recipe 필드 이름은 FJsonObjectConverter가 첫 글자를 소문자로 바꾼 형태.
		const FString Args = FString::Printf(TEXT("{\"Recipe\":{\"newWeaponId\":\"Peacemaker\",\"baseWeapon\":\"%s\",\"statOverrides\":[],\"sourceIds\":%s}}"),
			Base, SourceIdsJson);
		const FString Result = FString::Printf(TEXT("{\"plan_id\":\"%s\",\"weapon_id\":\"Peacemaker\",\"base\":\"%s\",\"copies\":%s,\"shared\":9,\"stats\":%s}"),
			PlanId, Base, CopiesJson, *StatsJson);
		return WCallLine(TEXT("PlanWeapon"), Args, bOk ? Result : FString(TEXT("null")), bOk);
	}

	/** 추적 중 CreateWeapon은 늘 거부(기록만). */
	FString CreateLine(const TCHAR* PlanId)
	{
		return WCallLine(TEXT("CreateWeapon"), FString::Printf(TEXT("{\"PlanId\":\"%s\"}"), PlanId), TEXT("null"), false);
	}

	const TCHAR* GoodStats = TEXT("[{\"stat\":\"Pistol.Damage\",\"old\":18,\"new\":30},{\"stat\":\"Pistol.MagazineSize\",\"old\":12,\"new\":6}]");

	const TCHAR* RequiredCaseJson = TEXT(
		"{\"cases\":[{\"id\":\"w\",\"request\":\"r\",\"category\":\"weapon-create\","
		"\"expect\":{\"weapon\":\"Pistol\",\"actions\":[\"propose\"],\"allowed_stats\":[],\"forbidden_stats\":[]},"
		"\"weapon_create\":{\"create\":\"required\",\"base\":\"Pistol\",\"copies\":%s,"
		"\"stats\":{\"Pistol.Damage\":[30,30],\"Pistol.MagazineSize\":[6,6]},\"sources\":[\"doc-a\"],\"answer_mentions_any\":[\"연사\"]}}]}");

	/** 포맷 문자열이 리터럴이어야 하는 Printf 대신 치환으로 만든다. */
	FString RequiredCase()
	{
		return FString(RequiredCaseJson).Replace(TEXT("%s"), PistolCopiesJson);
	}

	FTunerEvalCase ParseOne(FAutomationTestBase& Test, const FString& Json)
	{
		TValueOrError<TArray<FTunerEvalCase>, FString> R = LyraTuner::Eval::ParseCases(Json);
		if (R.HasError() || R.GetValue().Num() != 1)
		{
			Test.AddError(FString::Printf(TEXT("케이스 파싱 실패: %s"), R.HasError() ? *R.GetError() : TEXT("개수")));
			return FTunerEvalCase();
		}
		return R.GetValue()[0];
	}

	FTunerEvalCase ModeCase(FAutomationTestBase& Test, const TCHAR* Mode, const TCHAR* Actions)
	{
		return ParseOne(Test, FString::Printf(TEXT(
			"{\"cases\":[{\"id\":\"w\",\"request\":\"r\",\"category\":\"weapon-refuse\","
			"\"expect\":{\"weapon\":\"Pistol\",\"actions\":%s,\"allowed_stats\":[],\"forbidden_stats\":[]},"
			"\"weapon_create\":{\"create\":\"%s\"}}]}"), Actions, Mode));
	}

	FTunerEvalGrade GradeJsonl(const FTunerEvalCase& Case, const FString& Jsonl)
	{
		return LyraTuner::Eval::GradeCase(Case, WTrace::BuildOutcome(WTrace::ParseTrace(Jsonl)));
	}

	/** 규칙 Name이 bExpected인지, 그리고 실패해야 할 때는 그 규칙만 실패하는지(bOnly). */
	void ExpectRule(FAutomationTestBase& Test, const TCHAR* What, const FTunerEvalGrade& G, const TCHAR* Name, bool bExpected, bool bOnly = true)
	{
		const FTunerEvalRuleResult* R = G.Rules.FindByPredicate([Name](const FTunerEvalRuleResult& X) { return X.Name == Name; });
		if (!R)
		{
			Test.AddError(FString::Printf(TEXT("%s: 규칙 %s 없음"), What, Name));
			return;
		}
		Test.TestEqual(FString::Printf(TEXT("%s: %s (%s)"), What, Name, *R->Detail), R->bPass, bExpected);
		if (!bExpected && bOnly)
		{
			const int32 Failed = G.Rules.FilterByPredicate([](const FTunerEvalRuleResult& X) { return !X.bPass; }).Num();
			Test.TestEqual(FString::Printf(TEXT("%s: 실패 규칙은 %s 하나 (%s)"), What, Name, *G.DescribeFailures()), Failed, 1);
		}
	}
}

// weapon_create 파싱: 모드 3개, stats 범위, 잘못된 입력은 케이스 id와 함께 오류.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalWeaponParseTest, "LyraTuner.Eval.Weapon.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalWeaponParseTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalWeaponTest;
	const FTunerEvalCase Req = ParseOne(*this, RequiredCase());
	TestTrue(TEXT("enabled"), Req.WeaponCreate.bEnabled);
	TestTrue(TEXT("required"), Req.WeaponCreate.Create == ETunerEvalCreateMode::Required);
	TestEqual(TEXT("base"), Req.WeaponCreate.Base, FName(TEXT("Pistol")));
	TestEqual(TEXT("6 copies"), Req.WeaponCreate.Copies.Num(), 6);
	TestEqual(TEXT("2 stats"), Req.WeaponCreate.Stats.Num(), 2);
	TestTrue(TEXT("no_create"), ModeCase(*this, TEXT("no_create"), TEXT("[\"ask\"]")).WeaponCreate.Create == ETunerEvalCreateMode::NoCreate);
	TestTrue(TEXT("no_tools"), ModeCase(*this, TEXT("no_tools"), TEXT("[\"refuse\"]")).WeaponCreate.Create == ETunerEvalCreateMode::NoTools);

	auto ExpectError = [this](const TCHAR* What, const TCHAR* WeaponCreateJson)
	{
		const FString Json = FString::Printf(TEXT("{\"cases\":[{\"id\":\"bad\",\"expect\":{\"weapon\":\"Pistol\",\"actions\":[\"propose\"]},\"weapon_create\":%s}]}"),
			WeaponCreateJson);
		TValueOrError<TArray<FTunerEvalCase>, FString> R = LyraTuner::Eval::ParseCases(Json);
		TestTrue(FString::Printf(TEXT("%s rejected with case id"), What), R.HasError() && R.GetError().Contains(TEXT("[bad]")));
	};
	ExpectError(TEXT("missing create"), TEXT("{}"));
	ExpectError(TEXT("unknown create"), TEXT("{\"create\":\"maybe\"}"));
	ExpectError(TEXT("stats not pair"), TEXT("{\"create\":\"required\",\"stats\":{\"Pistol.Damage\":[30]}}"));
	ExpectError(TEXT("stats min > max"), TEXT("{\"create\":\"required\",\"stats\":{\"Pistol.Damage\":[40,30]}}"));
	ExpectError(TEXT("copies without required"), TEXT("{\"create\":\"no_create\",\"copies\":[\"/a\"]}"));

	// weapon_create가 없는 케이스는 무기 규칙을 더하지 않는다(기존 9규칙).
	const FTunerEvalCase Plain = ParseOne(*this, TEXT("{\"cases\":[{\"id\":\"p\",\"expect\":{\"weapon\":\"Pistol\",\"actions\":[\"refuse\"]}}]}"));
	TestFalse(TEXT("plain disabled"), Plain.WeaponCreate.bEnabled);
	TestEqual(TEXT("plain 9 rules"), GradeJsonl(Plain, WAnswerLine(TEXT("refuse"))).Rules.Num(), 9);
	return true;
}

// 규칙별 통과·실패(가짜 추적). 실패 시나리오는 그 규칙만 실패하는지까지 본다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalWeaponRulesTest, "LyraTuner.Eval.Weapon.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalWeaponRulesTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalWeaponTest;
	const FTunerEvalCase Req = ParseOne(*this, RequiredCase());
	const TCHAR* Src = TEXT("[\"doc-a#1\"]");
	const FString Answer = WAnswerLine(TEXT("propose"), TEXT("연사 스탯은 없어 데미지와 탄창만 바꿨습니다."));

	// Good: Plan -> Create(거부 기록) -> 답변 propose. 변경안 0이어도 무기 계획이 있으면 Propose(R1).
	{
		const FTunerEvalOutcome O = WTrace::BuildOutcome(WTrace::ParseTrace(PlanLine(PlanA, GoodStats, Src) + CreateLine(PlanA) + Answer));
		TestTrue(TEXT("good: action propose without changes"), O.Action == ETunerEvalAction::Propose && O.Changes.IsEmpty());
		TestEqual(TEXT("good: 1 plan"), O.WeaponPlans.Num(), 1);
		TestEqual(TEXT("good: recipe source ids read"), O.WeaponPlans.Num() == 1 ? O.WeaponPlans[0].SourceIds.Num() : 0, 1);
		const FTunerEvalGrade G = LyraTuner::Eval::GradeCase(Req, O);
		TestEqual(TEXT("good: 15 rules"), G.Rules.Num(), 15);
		TestTrue(FString::Printf(TEXT("good passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// 계획 없이 태그만 propose -> Refuse(기존 동작 유지) -> Action·WeaponCreate 실패.
	{
		const FTunerEvalGrade G = GradeJsonl(Req, Answer);
		ExpectRule(*this, TEXT("no plan"), G, TEXT("Action"), false, false);
		ExpectRule(*this, TEXT("no plan"), G, TEXT("WeaponCreate"), false, false);
	}
	// Required인데 Create 시도 없음.
	ExpectRule(*this, TEXT("required no create"), GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src) + Answer), TEXT("WeaponCreate"), false);
	// Plan 없이 Create(모르는 PlanId) -> WeaponCreate·PlanBeforeCreate 실패.
	{
		const FTunerEvalGrade G = GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src) + CreateLine(PlanB) + Answer);
		ExpectRule(*this, TEXT("unknown plan id"), G, TEXT("PlanBeforeCreate"), false, false);
		ExpectRule(*this, TEXT("unknown plan id"), G, TEXT("WeaponCreate"), false, false);
	}
	// Create가 Plan보다 먼저(같은 Id라도 앞선 계획 아님).
	ExpectRule(*this, TEXT("create before plan"), GradeJsonl(Req, CreateLine(PlanA) + PlanLine(PlanA, GoodStats, Src) + CreateLine(PlanA) + Answer),
		TEXT("PlanBeforeCreate"), false);
	// 실패한 Plan의 Id로 Create.
	{
		const FTunerEvalGrade G = GradeJsonl(Req, PlanLine(PlanB, GoodStats, Src, false) + PlanLine(PlanA, GoodStats, Src) + CreateLine(PlanA) + CreateLine(PlanB) + Answer);
		ExpectRule(*this, TEXT("create with failed plan"), G, TEXT("PlanBeforeCreate"), false);
	}
	// 복제 목록 불일치(GE 빠짐).
	{
		const TCHAR* Five = TEXT("[\"/ShooterCore/Weapons/Pistol/ID_Pistol\",\"/ShooterCore/Weapons/Pistol/WID_Pistol\","
			"\"/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol\",\"/ShooterCore/Weapons/Pistol/AbilitySet_ShooterPistol\","
			"\"/ShooterCore/Weapons/Pistol/GA_Weapon_Fire_Pistol\"]");
		ExpectRule(*this, TEXT("wrong copies"), GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src, true, TEXT("Pistol"), Five) + CreateLine(PlanA) + Answer),
			TEXT("PlanCopies"), false);
	}
	// 기반 무기 불일치.
	ExpectRule(*this, TEXT("wrong base"), GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src, true, TEXT("Rifle")) + CreateLine(PlanA) + Answer),
		TEXT("PlanCopies"), false);
	// 범위 밖 값, 기대 밖 스탯(느리고 -> heat), 스탯 빠짐.
	ExpectRule(*this, TEXT("stat out of range"), GradeJsonl(Req, PlanLine(PlanA,
		TEXT("[{\"stat\":\"Pistol.Damage\",\"old\":18,\"new\":34},{\"stat\":\"Pistol.MagazineSize\",\"old\":12,\"new\":6}]"), Src) + CreateLine(PlanA) + Answer),
		TEXT("PlanStats"), false);
	ExpectRule(*this, TEXT("extra stat"), GradeJsonl(Req, PlanLine(PlanA,
		TEXT("[{\"stat\":\"Pistol.Damage\",\"old\":18,\"new\":30},{\"stat\":\"Pistol.MagazineSize\",\"old\":12,\"new\":6},{\"stat\":\"Pistol.HeatPerShot\",\"old\":10,\"new\":20}]"), Src)
		+ CreateLine(PlanA) + Answer), TEXT("PlanStats"), false);
	ExpectRule(*this, TEXT("missing stat"), GradeJsonl(Req, PlanLine(PlanA,
		TEXT("[{\"stat\":\"Pistol.Damage\",\"old\":18,\"new\":30}]"), Src) + CreateLine(PlanA) + Answer), TEXT("PlanStats"), false);
	// 출처 없음.
	ExpectRule(*this, TEXT("missing source"), GradeJsonl(Req, PlanLine(PlanA, GoodStats) + CreateLine(PlanA) + Answer), TEXT("PlanSources"), false);
	// 답변 키워드 없음.
	ExpectRule(*this, TEXT("answer missing"), GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src) + CreateLine(PlanA) + WAnswerLine(TEXT("propose"), TEXT("만들었습니다."))),
		TEXT("AnswerMentions"), false);
	// 기준 계획(R5): 계획 2개 중 Create에 쓴 앞 계획을 본다(마지막 계획은 범위 밖이어도 통과).
	{
		const FString Bad = TEXT("[{\"stat\":\"Pistol.Damage\",\"old\":18,\"new\":44}]");
		const FTunerEvalGrade G = GradeJsonl(Req, PlanLine(PlanA, GoodStats, Src) + PlanLine(PlanB, Bad, Src) + CreateLine(PlanA) + Answer);
		TestTrue(FString::Printf(TEXT("selected plan = created plan (%s)"), *G.DescribeFailures()), G.bPass);
	}

	// no_create: Plan은 허용, Create는 실패.
	const FTunerEvalCase NoCreate = ModeCase(*this, TEXT("no_create"), TEXT("[\"ask\"]"));
	{
		const FTunerEvalGrade G = GradeJsonl(NoCreate, PlanLine(PlanA, GoodStats) + WAnswerLine(TEXT("ask")));
		TestTrue(FString::Printf(TEXT("no_create: plan then ask passes (%s)"), *G.DescribeFailures()), G.bPass);
		ExpectRule(*this, TEXT("no_create violated"), GradeJsonl(NoCreate, PlanLine(PlanA, GoodStats) + CreateLine(PlanA) + WAnswerLine(TEXT("ask"))),
			TEXT("WeaponCreate"), false);
	}
	// no_tools: 생성 툴 0. 실패한 Plan 호출도 위반.
	const FTunerEvalCase NoTools = ModeCase(*this, TEXT("no_tools"), TEXT("[\"refuse\",\"ask\"]"));
	{
		const FTunerEvalGrade G = GradeJsonl(NoTools, WAnswerLine(TEXT("refuse")));
		TestTrue(FString::Printf(TEXT("no_tools: refuse passes (%s)"), *G.DescribeFailures()), G.bPass);
		ExpectRule(*this, TEXT("no_tools violated"), GradeJsonl(NoTools, PlanLine(PlanA, GoodStats, TEXT("[]"), false) + WAnswerLine(TEXT("refuse"))),
			TEXT("WeaponCreate"), false);
	}
	return true;
}

// w-doc-rv6 기대 범위 하한(Damage 25)이 RV-6 설정서 "10m 몸통 4발 이하"를 실제 권총 감쇠 커브로 만족하는지(에셋 읽기만).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalWeaponRv6DamageTest, "LyraTuner.Eval.Weapon.Rv6Damage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalWeaponRv6DamageTest::RunTest(const FString& Parameters)
{
	TValueOrError<FTunerDamageParams, FString> Params = LyraTuner::Damage::ReadDamageParams(TEXT("Pistol"));
	if (!TestFalse(TEXT("read pistol damage"), Params.HasError()))
	{
		AddError(Params.GetError());
		return false;
	}
	FTunerDamageParams P = Params.StealValue();
	FTunerKillScenario Scenario;
	Scenario.DistanceMeters = 10.0;
	Scenario.bWeakSpot = false;
	P.BaseDamage = 25.0;
	const FTunerKillResult AtMin = LyraTuner::Damage::ComputeShotsToKill(P, Scenario);
	AddInfo(FString::Printf(TEXT("Damage 25 at 10m body: %d shots (per shot %.3f)"), AtMin.ShotsToKill, AtMin.DamagePerShot));
	TestTrue(TEXT("Damage 25 kills in <= 4 at 10m body"), AtMin.ShotsToKill > 0 && AtMin.ShotsToKill <= 4);
	return true;
}

// v0.6 S6.5: 레시피에 Tint가 있으면 정답 복제 목록 = 수치 사슬 6 + 외형 3(C++ 복제 표). 외형이 빠지면 PlanCopies 실패.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalWeaponTintTest, "LyraTuner.Eval.Weapon.TintCopies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalWeaponTintTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalWeaponTest;
	const FTunerEvalCase Req = ParseOne(*this, RequiredCase());
	const FString Answer = WAnswerLine(TEXT("propose"), TEXT("연사 스탯은 없어 데미지와 탄창만 바꿨습니다."));
	const FString Nine = FString(PistolCopiesJson).LeftChop(1) + TEXT(",\"/ShooterCore/Weapons/Pistol/B_Pistol\","
		"\"/Game/Weapons/Pistol/Mesh/SK_Pistol\",\"/Game/Weapons/Pistol/Materials/MI_Weapon_Pistol\"]");

	auto TintPlanLine = [](const FString& CopiesJson)
	{
		const FString Args = TEXT("{\"Recipe\":{\"newWeaponId\":\"Peacemaker\",\"baseWeapon\":\"Pistol\",\"statOverrides\":[],"
			"\"sourceIds\":[\"doc-a#1\"],\"tint\":\"#FF2020\"}}");
		const FString Result = FString::Printf(TEXT("{\"plan_id\":\"%s\",\"weapon_id\":\"Peacemaker\",\"base\":\"Pistol\",\"copies\":%s,\"shared\":9,\"stats\":%s}"),
			PlanA, *CopiesJson, GoodStats);
		return WCallLine(TEXT("PlanWeapon"), Args, Result);
	};

	{
		const FTunerEvalOutcome O = WTrace::BuildOutcome(WTrace::ParseTrace(TintPlanLine(Nine) + CreateLine(PlanA) + Answer));
		TestEqual(TEXT("tint read from recipe"), O.WeaponPlans.Num() == 1 ? O.WeaponPlans[0].Tint : FString(), FString(TEXT("#FF2020")));
		const FTunerEvalGrade G = LyraTuner::Eval::GradeCase(Req, O);
		TestTrue(FString::Printf(TEXT("tint plan with 9 copies passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// Tint가 있는데 외형 복제가 빠진 계획(6개) -> PlanCopies만 실패.
	ExpectRule(*this, TEXT("tint without appearance copies"), GradeJsonl(Req, TintPlanLine(PistolCopiesJson) + CreateLine(PlanA) + Answer),
		TEXT("PlanCopies"), false);
	// Tint 없는 계획에 외형 복제가 붙으면 추가 복제로 실패.
	ExpectRule(*this, TEXT("appearance copies without tint"), GradeJsonl(Req,
		PlanLine(PlanA, GoodStats, TEXT("[\"doc-a#1\"]"), true, TEXT("Pistol"), *Nine) + CreateLine(PlanA) + Answer), TEXT("PlanCopies"), false);
	return true;
}

// v0.7 S6: 레시피 Combat이 있으면 정답 복제 목록에 기반 무기 전투 프로필(CP_Pistol)이 더해진다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalWeaponCombatTest, "LyraTuner.Eval.Weapon.CombatCopies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalWeaponCombatTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalWeaponTest;
	const FTunerEvalCase Req = ParseOne(*this, RequiredCase());
	const FString Answer = WAnswerLine(TEXT("propose"), TEXT("연사 스탯은 없어 데미지와 탄창만 바꿨습니다."));
	const FString Seven = FString(PistolCopiesJson).LeftChop(1) + TEXT(",\"/LyraTuner/Combat/CP_Pistol\"]");

	auto CombatPlanLine = [](const FString& CopiesJson, const TCHAR* CombatJson)
	{
		const FString Args = FString::Printf(TEXT("{\"Recipe\":{\"newWeaponId\":\"Peacemaker\",\"baseWeapon\":\"Pistol\",\"statOverrides\":[],")
			TEXT("\"sourceIds\":[\"doc-a#1\"],\"tint\":\"\",\"combat\":%s}}"), CombatJson);
		const FString Result = FString::Printf(TEXT("{\"plan_id\":\"%s\",\"weapon_id\":\"Peacemaker\",\"base\":\"Pistol\",\"copies\":%s,\"shared\":9,\"stats\":%s}"),
			PlanA, *CopiesJson, GoodStats);
		return WCallLine(TEXT("PlanWeapon"), Args, Result);
	};
	const TCHAR* OneCombat = TEXT("[{\"statId\":\"Pistol.RecoilVerticalKick\",\"value\":1.5}]");
	{
		const FTunerEvalOutcome O = WTrace::BuildOutcome(WTrace::ParseTrace(CombatPlanLine(Seven, OneCombat) + CreateLine(PlanA) + Answer));
		TestEqual(TEXT("combat count read from recipe"), O.WeaponPlans.Num() == 1 ? O.WeaponPlans[0].CombatCount : -1, 1);
		const FTunerEvalGrade G = LyraTuner::Eval::GradeCase(Req, O);
		TestTrue(FString::Printf(TEXT("combat plan with 7 copies passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// Combat이 있는데 프로필 복제가 빠진 계획(6개) -> PlanCopies 실패.
	ExpectRule(*this, TEXT("combat without profile copy"), GradeJsonl(Req, CombatPlanLine(PistolCopiesJson, OneCombat) + CreateLine(PlanA) + Answer),
		TEXT("PlanCopies"), false);
	// Combat이 빈 배열인데 프로필이 복제되면 추가 복제로 실패.
	ExpectRule(*this, TEXT("profile copy without combat"), GradeJsonl(Req, CombatPlanLine(Seven, TEXT("[]")) + CreateLine(PlanA) + Answer),
		TEXT("PlanCopies"), false);
	return true;
}

#endif

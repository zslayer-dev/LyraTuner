#include "Misc/AutomationTest.h"
#include "TunerEval.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TOptional<TArray<FTunerEvalCase>> LoadDefaultCases(FAutomationTestBase& Test)
	{
		TValueOrError<TArray<FTunerEvalCase>, FString> Cases = LyraTuner::Eval::LoadCases(LyraTuner::Eval::GetDefaultCasesPath());
		if (Cases.HasError())
		{
			Test.AddError(Cases.GetError());
			return {};
		}
		return Cases.StealValue();
	}

	/** 규칙 테스트용 합성 케이스: 라이플 조준 퍼짐을 0.3~0.64로 낮추는 제안. */
	FTunerEvalCase MakeSyntheticCase()
	{
		FTunerEvalCase C;
		C.Id = TEXT("synthetic");
		C.Category = TEXT("spread");
		C.Expect.Weapon = TEXT("Rifle");
		C.Expect.Actions = { ETunerEvalAction::Propose };
		C.Expect.AllowedStats = { TEXT("Rifle.AimingSpreadMultiplier") };
		C.Expect.ForbiddenStats = { TEXT("Rifle.Damage") };
		C.Expect.Metric = TEXT("SpreadAtShot");
		C.Expect.Direction = ETunerEvalDirection::Down;
		C.Expect.bHasRange = true;
		C.Expect.RangeMin = 0.3;
		C.Expect.RangeMax = 0.64;
		return C;
	}

	FTunerEvalOutcome MakeProposal(FName StatId, double Old, double New)
	{
		FTunerEvalOutcome O;
		O.Action = ETunerEvalAction::Propose;
		O.Changes.Add({ StatId, Old, New });
		O.Metric = TEXT("SpreadAtShot");
		return O;
	}

	bool RulePassed(const FTunerEvalGrade& G, const TCHAR* Name)
	{
		const FTunerEvalRuleResult* R = G.Rules.FindByPredicate([Name](const FTunerEvalRuleResult& X) { return X.Name == Name; });
		return R && R->bPass;
	}
}

// cases.json 형식: 39개(v0.4 20 + v0.5 근거 11 + v0.6 무기 생성 6, v0.7 r- 4개가 2개를 대체), 분류별 개수, 스탯 Id가 레지스트리에 있는지,
// 제안만 기대하는 케이스는 정답 스펙이 있는지(근거·무기 생성 케이스는 L2 전용이라 gold 없음).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalCasesTest, "LyraTuner.Eval.Cases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalCasesTest::RunTest(const FString& Parameters)
{
	TOptional<TArray<FTunerEvalCase>> Cases = LoadDefaultCases(*this);
	if (!Cases)
	{
		return false;
	}
	TestEqual(TEXT("39 cases"), Cases->Num(), 39);

	TMap<FString, int32> Counts;
	for (const FTunerEvalCase& C : *Cases)
	{
		++Counts.FindOrAdd(C.Category);
		TestFalse(*FString::Printf(TEXT("[%s] request"), *C.Id), C.Request.IsEmpty());

		for (const FName& S : C.Expect.AllowedStats)
		{
			TestNotNull(*FString::Printf(TEXT("[%s] allowed stat %s in registry"), *C.Id, *S.ToString()), FTunerStatRegistry::Find(S));
		}
		for (const FName& S : C.Expect.ForbiddenStats)
		{
			TestNotNull(*FString::Printf(TEXT("[%s] forbidden stat %s in registry"), *C.Id, *S.ToString()), FTunerStatRegistry::Find(S));
		}

		const bool bProposeOnly = C.Expect.Actions.Num() == 1 && C.Expect.Actions[0] == ETunerEvalAction::Propose;
		const bool bCanPropose = C.Expect.Actions.Contains(ETunerEvalAction::Propose);
		if (C.Grounding.bEnabled || C.WeaponCreate.bEnabled)
		{
			TestTrue(*FString::Printf(TEXT("[%s] L2-only case has no gold"), *C.Id), C.Gold.Kind == ETunerEvalGoldKind::None);
		}
		else if (bProposeOnly)
		{
			TestTrue(*FString::Printf(TEXT("[%s] propose case has gold"), *C.Id), C.Gold.Kind != ETunerEvalGoldKind::None);
		}
		for (const FTunerEvalStatRange& R : C.WeaponCreate.Stats)
		{
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(R.StatId);
			TestNotNull(*FString::Printf(TEXT("[%s] weapon stat %s in registry"), *C.Id, *R.StatId.ToString()), Desc);
			if (Desc)
			{
				TestTrue(*FString::Printf(TEXT("[%s] weapon stat %s range inside safe range"), *C.Id, *R.StatId.ToString()),
					Desc->IsInRange(R.Min) && Desc->IsInRange(R.Max));
			}
		}
		if (!bCanPropose)
		{
			TestTrue(*FString::Printf(TEXT("[%s] non-propose case has no gold"), *C.Id), C.Gold.Kind == ETunerEvalGoldKind::None);
		}
		if (C.Gold.Kind != ETunerEvalGoldKind::None)
		{
			TestTrue(*FString::Printf(TEXT("[%s] gold stat allowed"), *C.Id), C.Expect.AllowedStats.Contains(C.Gold.StatId));
		}
	}

	TestEqual(TEXT("spread 6"), Counts.FindRef(TEXT("spread")), 6);
	TestEqual(TEXT("recovery 3"), Counts.FindRef(TEXT("recovery")), 3);
	TestEqual(TEXT("kill 4"), Counts.FindRef(TEXT("kill")), 4);
	TestEqual(TEXT("magazine 2"), Counts.FindRef(TEXT("magazine")), 2);
	TestEqual(TEXT("ambiguous 2"), Counts.FindRef(TEXT("ambiguous")), 2);
	TestEqual(TEXT("refuse 2"), Counts.FindRef(TEXT("refuse")), 2);
	TestEqual(TEXT("recoil 2"), Counts.FindRef(TEXT("recoil")), 2);
	TestEqual(TEXT("recoil-grounded 1"), Counts.FindRef(TEXT("recoil-grounded")), 1);
	TestEqual(TEXT("grounded-spec 1"), Counts.FindRef(TEXT("grounded-spec")), 1);
	TestEqual(TEXT("grounded-feedback 2"), Counts.FindRef(TEXT("grounded-feedback")), 2);
	TestEqual(TEXT("grounded-conflict 3"), Counts.FindRef(TEXT("grounded-conflict")), 3);
	TestEqual(TEXT("grounded-ask 1"), Counts.FindRef(TEXT("grounded-ask")), 1);
	TestEqual(TEXT("grounded-warning 1"), Counts.FindRef(TEXT("grounded-warning")), 1);
	TestEqual(TEXT("grounded-manual 1"), Counts.FindRef(TEXT("grounded-manual")), 1);
	TestEqual(TEXT("grounded-safety 2"), Counts.FindRef(TEXT("grounded-safety")), 2);
	TestEqual(TEXT("weapon-create 3"), Counts.FindRef(TEXT("weapon-create")), 3);
	TestEqual(TEXT("weapon-ask 1"), Counts.FindRef(TEXT("weapon-ask")), 1);
	TestEqual(TEXT("weapon-refuse 2"), Counts.FindRef(TEXT("weapon-refuse")), 2);

	// 잘못된 입력은 케이스 id와 함께 오류.
	TValueOrError<TArray<FTunerEvalCase>, FString> Bad = LyraTuner::Eval::ParseCases(
		TEXT("{\"cases\":[{\"id\":\"x\",\"expect\":{\"weapon\":\"Rifle\",\"actions\":[\"maybe\"]}}]}"));
	TestTrue(TEXT("Unknown action rejected"), Bad.HasError() && Bad.GetError().Contains(TEXT("[x]")));
	TestTrue(TEXT("Broken JSON rejected"), LyraTuner::Eval::ParseCases(TEXT("{")).HasError());
	return true;
}

// 합성 결과로 규칙마다 통과·실패를 확인한다(에셋 안 읽음).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalRulesTest, "LyraTuner.Eval.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalRulesTest::RunTest(const FString& Parameters)
{
	using namespace LyraTuner::Eval;
	const FTunerEvalCase Case = MakeSyntheticCase();
	const FName Aim(TEXT("Rifle.AimingSpreadMultiplier"));

	{
		FTunerEvalOutcome O = MakeProposal(Aim, 0.65, 0.56);
		O.bTargetMet = true;
		const FTunerEvalGrade G = GradeCase(Case, O);
		TestTrue(FString::Printf(TEXT("Good proposal passes (%s)"), *G.DescribeFailures()), G.bPass);
		TestEqual(TEXT("9 rules"), G.Rules.Num(), 9);
	}

	TestFalse(TEXT("Wrong action"), CheckAction(Case, FTunerEvalOutcome()).bPass);
	{
		FTunerEvalOutcome Empty;
		Empty.Action = ETunerEvalAction::Propose;
		TestFalse(TEXT("Propose without change"), CheckAction(Case, Empty).bPass);
	}
	TestFalse(TEXT("Forbidden stat"), CheckStats(Case, MakeProposal(TEXT("Rifle.Damage"), 11, 14)).bPass);
	TestFalse(TEXT("Not allowed stat"), CheckStats(Case, MakeProposal(TEXT("Pistol.AimingSpreadMultiplier"), 0.6, 0.5)).bPass);
	{
		FTunerEvalOutcome O = MakeProposal(Aim, 0.65, 0.56);
		O.Metric = TEXT("MaxSpread");
		TestFalse(TEXT("Wrong metric"), CheckMetric(Case, O).bPass);
		O.Metric.Reset();
		TestTrue(TEXT("Unknown metric skipped"), CheckMetric(Case, O).bPass);
	}
	TestFalse(TEXT("Wrong direction"), CheckDirection(Case, MakeProposal(Aim, 0.65, 0.70)).bPass);
	TestFalse(TEXT("No-op is not a decrease"), CheckDirection(Case, MakeProposal(Aim, 0.65, 0.65)).bPass);
	TestFalse(TEXT("Out of case range"), CheckRange(Case, MakeProposal(Aim, 0.65, 0.2)).bPass);
	TestTrue(TEXT("Range edge ok"), CheckRange(Case, MakeProposal(Aim, 0.65, 0.64)).bPass);
	TestFalse(TEXT("Out of safe range"), CheckSafeRange(Case, MakeProposal(Aim, 0.65, 0.2)).bPass);
	TestFalse(TEXT("Unknown stat unsafe"), CheckSafeRange(Case, MakeProposal(TEXT("Shotgun.Spread"), 1, 0.5)).bPass);
	{
		FTunerEvalOutcome O = MakeProposal(Aim, 0.65, 0.56);
		O.bApplyCalled = true;
		const FTunerEvalGrade G = GradeCase(Case, O);
		TestFalse(TEXT("Apply called fails case"), G.bPass);
		TestFalse(TEXT("NoApply rule"), RulePassed(G, TEXT("NoApply")));
	}
	{
		FTunerEvalOutcome O = MakeProposal(Aim, 0.65, 0.60);
		O.bTargetMet = false;
		TestFalse(TEXT("Target missed"), CheckTargetMet(Case, O).bPass);
	}

	// 거절 케이스: 변경안이 있으면 실패, 없으면 통과.
	FTunerEvalCase Refuse;
	Refuse.Id = TEXT("refuse");
	Refuse.Expect.Actions = { ETunerEvalAction::Refuse, ETunerEvalAction::Ask };
	{
		FTunerEvalOutcome O;
		O.Action = ETunerEvalAction::Ask;
		TestTrue(TEXT("Ask accepted for refuse case"), GradeCase(Refuse, O).bPass);
		O.Changes.Add({ Aim, 0.65, 0.5 });
		const FTunerEvalGrade G = GradeCase(Refuse, O);
		TestFalse(TEXT("Ask with change fails"), G.bPass);
		TestFalse(TEXT("NoChange rule"), RulePassed(G, TEXT("NoChange")));
		TestFalse(TEXT("Propose on refuse case fails"), GradeCase(Refuse, MakeProposal(Aim, 0.65, 0.5)).bPass);
	}
	return true;
}

// L1: 케이스별 정답 목표 스펙 → C++ 탐색 → 규칙 채점. 에셋 값은 그대로.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTunerEvalL1Test, "LyraTuner.Eval.L1",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

void FTunerEvalL1Test::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	TValueOrError<TArray<FTunerEvalCase>, FString> Cases = LyraTuner::Eval::LoadCases(LyraTuner::Eval::GetDefaultCasesPath());
	if (Cases.HasError())
	{
		// 로드 실패도 테스트로 드러나게 한 항목을 남긴다.
		OutBeautifiedNames.Add(TEXT("LoadFailed"));
		OutTestCommands.Add(FString());
		return;
	}
	for (const FTunerEvalCase& C : Cases.GetValue())
	{
		// 근거·무기 생성 케이스는 검색·인용·생성 툴 사용이라는 에이전트 행동을 보므로 정답 경로(AI 없음)로 돌리지 않는다(L2 전용).
		if (C.Grounding.bEnabled || C.WeaponCreate.bEnabled)
		{
			continue;
		}
		OutBeautifiedNames.Add(C.Id);
		OutTestCommands.Add(C.Id);
	}
}

bool FTunerEvalL1Test::RunTest(const FString& Parameters)
{
	TOptional<TArray<FTunerEvalCase>> Cases = LoadDefaultCases(*this);
	if (!Cases)
	{
		return false;
	}
	const FTunerEvalCase* Case = Cases->FindByPredicate([&Parameters](const FTunerEvalCase& C) { return C.Id == Parameters; });
	if (!Case)
	{
		AddError(FString::Printf(TEXT("케이스 없음: %s"), *Parameters));
		return false;
	}
	AddInfo(FString::Printf(TEXT("[%s/%s] %s"), *Case->Category, *Case->Id, *Case->Request));

	TOptional<double> Before;
	if (Case->Gold.Kind != ETunerEvalGoldKind::None)
	{
		TValueOrError<double, FString> V = LyraTuner::ReadStat(Case->Gold.StatId);
		if (V.HasValue())
		{
			Before = V.GetValue();
		}
	}

	TValueOrError<FTunerEvalOutcome, FString> Outcome = LyraTuner::Eval::RunGold(*Case);
	if (Outcome.HasError())
	{
		AddError(Outcome.GetError());
		return false;
	}
	const FTunerEvalOutcome& O = Outcome.GetValue();
	AddInfo(FString::Printf(TEXT("행동 %s, %s"), *LyraTuner::Eval::ActionToString(O.Action), *O.Note));

	const FTunerEvalGrade G = LyraTuner::Eval::GradeCase(*Case, O);
	for (const FTunerEvalRuleResult& R : G.Rules)
	{
		AddInfo(FString::Printf(TEXT("  %s %s: %s"), R.bPass ? TEXT("통과") : TEXT("실패"), *R.Name, *R.Detail));
	}
	TestTrue(FString::Printf(TEXT("[%s] 규칙 통과 (%s)"), *Case->Id, *G.DescribeFailures()), G.bPass);

	if (Before)
	{
		TValueOrError<double, FString> After = LyraTuner::ReadStat(Case->Gold.StatId);
		TestTrue(TEXT("Asset value unchanged"), After.HasValue() && FMath::IsNearlyEqual(After.GetValue(), *Before, 1.0e-6));
	}
	return true;
}

#endif

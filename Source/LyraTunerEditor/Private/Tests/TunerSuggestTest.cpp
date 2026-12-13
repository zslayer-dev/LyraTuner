#include "Misc/AutomationTest.h"
#include "TunerChangeOps.h"
#include "TunerSpreadReport.h"
#include "TunerStatOps.h"
#include "TunerSuggest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	FTunerSpreadSimResult MakeSim(std::initializer_list<double> Angles, double Recovery)
	{
		FTunerSpreadSimResult Sim;
		for (const double Angle : Angles)
		{
			FTunerShotSample& Shot = Sim.Shots.AddDefaulted_GetRef();
			Shot.ShotIndex = Sim.Shots.Num();
			Shot.FinalSpreadAngle = Angle;
			Shot.Multiplier = 0.5;
		}
		Sim.Shots[0].bFirstShotAccuracy = true;
		Sim.RecoveryTimeSecs = Recovery;
		Sim.FireIntervalSecs = 0.12;
		Sim.EffectiveFireIntervalSecs = 0.1333;
		Sim.Assumptions.Add(TEXT("가정 테스트 문장"));
		return Sim;
	}

	int32 CountLines(const FString& Text, const FString& Prefix)
	{
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		return Lines.FilterByPredicate([&Prefix](const FString& L) { return L.StartsWith(Prefix); }).Num();
	}
}

// 합성 결과로 표 형식 확인: 지표 행, 발 수만큼의 행, 목표 탄 굵게, 가정 목록.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerReportMarkdownTest, "LyraTuner.Report.Markdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerReportMarkdownTest::RunTest(const FString& Parameters)
{
	FTunerTargetSpec Spec;
	Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
	Spec.ShotIndex = 3;
	Spec.Compare = ETunerCompare::LessEqual;
	Spec.Target = 2.5;
	Spec.Scenario.ShotCount = 3;

	FTunerSearchResult R;
	R.StatId = TEXT("Test.Stat");
	R.CurrentValue = 0.65;
	R.CandidateValue = 0.52;
	R.bFound = true;
	R.BeforeSim = MakeSim({ 0.0, 2.0, 3.107 }, 1.32);
	R.AfterSim = MakeSim({ 0.0, 1.6, 2.486 }, 1.1);
	R.Before.bValid = true;
	R.Before.Value = 3.107;
	R.After.bValid = true;
	R.After.Value = 2.486;
	R.After.bPass = true;
	R.Evaluations = 54;

	const FString Md = LyraTuner::Report::FormatSearchMarkdown(R, Spec);
	AddInfo(Md);
	TestTrue(TEXT("Header"), Md.Contains(TEXT("### Test.Stat: 0.65 → 0.52 (제안)")));
	TestTrue(TEXT("Metric row"), Md.Contains(TEXT("| 3발째 퍼짐 | 3.107° | 2.486° | ≤ 2.500° | 불통과 → 통과 |")));
	TestEqual(TEXT("Per-shot rows"), CountLines(Md, TEXT("| 1 |")) + CountLines(Md, TEXT("| 2 |")) + CountLines(Md, TEXT("| **3** |")), 3);
	TestTrue(TEXT("Target shot bold"), Md.Contains(TEXT("| **3** | **3.107°** | **2.486°** |")));
	TestTrue(TEXT("First shot mark"), Md.Contains(TEXT("0.000° (첫 발)")));
	TestTrue(TEXT("Recovery"), Md.Contains(TEXT("변경 전 1.32s, 변경 후 1.10s")));
	TestTrue(TEXT("Evaluations"), Md.Contains(TEXT("시뮬레이션 54회")));
	TestTrue(TEXT("Assumption"), Md.Contains(TEXT("- 가정 테스트 문장")));

	TestEqual(TEXT("Summary"), LyraTuner::Report::SummarizeSearch(R, Spec),
		FString(TEXT("3발째 퍼짐 3.107° → 2.486° (목표 ≤ 2.500°, 시뮬레이터 기준)")));

	Spec.Compare = ETunerCompare::Approx;
	Spec.Tolerance = 0.05;
	TestEqual(TEXT("Approx target"), LyraTuner::Report::DescribeTarget(Spec), FString(TEXT("3발째 퍼짐 ≈ 2.500° ± 0.050°")));
	Spec.Metric = ETunerSpreadMetric::RecoveryTime;
	Spec.Compare = ETunerCompare::LessEqual;
	Spec.Target = 1.0;
	Spec.Tolerance = 0.0;
	TestEqual(TEXT("Recovery target"), LyraTuner::Report::DescribeTarget(Spec), FString(TEXT("회복 시간 ≤ 1.00s")));

	const FString SimMd = LyraTuner::Report::FormatSimMarkdown(TEXT("Rifle"), Spec.Scenario, R.BeforeSim);
	TestTrue(TEXT("Sim header"), SimMd.Contains(TEXT("### Rifle 탄퍼짐 시뮬레이션")));
	TestTrue(TEXT("Sim scenario"), SimMd.Contains(TEXT("3발, 조준·정지, 시작 heat Cold(최소)")));
	TestTrue(TEXT("Sim first shot"), SimMd.Contains(TEXT("첫 발 정확도")));
	TestTrue(TEXT("Sim interval"), SimMd.Contains(TEXT("발사 간격: 0.120s, 틱 양자화 후 실효 0.1333s")));
	return true;
}

// 실제 라이플: 시뮬레이션 리포트, 목표 → 변경안(0.56), 이미 충족·도달 불가면 변경안 없음. 에셋 값은 그대로.
// 12-04 시뮬 기본값을 PIE 실측에 맞춤(발사 → Tick, 9틱 간격): 10발째 2.882° → 0.56(이전 모델 3.107° → 0.52).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSuggestRifleTest, "LyraTuner.Suggest.Rifle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSuggestRifleTest::RunTest(const FString& Parameters)
{
	const FName StatId(TEXT("Rifle.AimingSpreadMultiplier"));

	TValueOrError<FTunerSimReport, FString> Sim = LyraTuner::Suggest::SimulateWeapon(TEXT("Rifle"), FTunerFireScenario());
	if (TestFalse(TEXT("Simulate rifle"), Sim.HasError()))
	{
		TestEqual(TEXT("10 shots"), Sim.GetValue().Result.Shots.Num(), 10);
		TestTrue(TEXT("Sim markdown"), Sim.GetValue().Markdown.Contains(TEXT("### Rifle 탄퍼짐 시뮬레이션")));
	}
	else
	{
		AddError(Sim.GetError());
	}
	TValueOrError<FTunerSimReport, FString> Bad = LyraTuner::Suggest::SimulateWeapon(TEXT("Rocket"), FTunerFireScenario());
	TestTrue(TEXT("Unknown weapon rejected with list"), Bad.HasError() && Bad.GetError().Contains(TEXT("Rifle")));

	auto Suggest = [this, StatId](double Target) -> TOptional<FTunerSuggestion>
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
		Spec.ShotIndex = 10;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = Target;
		TValueOrError<FTunerSuggestion, FString> R = LyraTuner::Suggest::SuggestForTarget(StatId, Spec, TEXT("10발째 조준 퍼짐을 줄여 주세요"));
		if (R.HasError())
		{
			AddError(R.GetError());
			return {};
		}
		return R.GetValue();
	};

	if (TOptional<FTunerSuggestion> S = Suggest(2.5))
	{
		TestTrue(TEXT("Proposed"), S->bProposed);
		TestTrue(TEXT("Proposal state"), S->Proposal.State == ETunerProposalState::Proposed);
		TestEqual(TEXT("Proposal old"), S->Proposal.OldValue, 0.65, 1.0e-4);
		TestEqual(TEXT("Proposal new"), S->Proposal.NewValue, 0.56, 1.0e-9);
		TestTrue(TEXT("Reason keeps request"), S->Proposal.Reason.StartsWith(TEXT("10발째 조준 퍼짐을 줄여 주세요")));
		TestTrue(TEXT("Reason has summary"), S->Proposal.Reason.Contains(TEXT("10발째 퍼짐 2.88")));
		TestTrue(TEXT("Markdown"), S->Markdown.Contains(TEXT("Rifle.AimingSpreadMultiplier: 0.65 → 0.56 (제안)")));
		AddInfo(S->Markdown);
		// 테스트 변경안은 거부 처리해 둔다(값은 바뀌지 않음).
		(void)LyraTuner::RejectChange(S->Proposal.Id);
	}

	if (TOptional<FTunerSuggestion> S = Suggest(6.0))
	{
		TestFalse(TEXT("Already satisfied: no proposal"), S->bProposed);
		TestTrue(TEXT("Already satisfied markdown"), S->Markdown.Contains(TEXT("(이미 충족)")));
	}

	if (TOptional<FTunerSuggestion> S = Suggest(0.5))
	{
		TestFalse(TEXT("Unreachable: no proposal"), S->bProposed);
		TestTrue(TEXT("Unreachable markdown"), S->Markdown.Contains(TEXT("(도달 불가)")));
	}

	TValueOrError<double, FString> Now = LyraTuner::ReadStat(StatId);
	TestTrue(TEXT("Asset value unchanged 0.65"), Now.HasValue() && FMath::IsNearlyEqual(Now.GetValue(), 0.65, 1.0e-4));
	return true;
}

#endif

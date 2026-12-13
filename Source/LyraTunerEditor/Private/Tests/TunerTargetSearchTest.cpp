#include "Misc/AutomationTest.h"
#include "TunerTargetSearch.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	/**
	 * 손계산용 합성 입력값: spread = 1 + heat, 발당 heat 1, 회복 없음, 첫 발 정확도 꺼짐.
	 * 조준·정지 기본 사격이면 k발째 최종 각도 = k × Aiming × 0.8.
	 */
	FTunerSpreadParams MakeSearchParams(double Aiming)
	{
		auto Linear = [](std::initializer_list<FVector2f> Keys)
		{
			FRichCurve Curve;
			for (const FVector2f& Key : Keys)
			{
				Curve.SetKeyInterpMode(Curve.AddKey(Key.X, Key.Y), RCIM_Linear);
			}
			return Curve;
		};

		FTunerSpreadParams P;
		P.WeaponId = TEXT("Synthetic");
		P.HeatToSpread = Linear({ FVector2f(0.0f, 1.0f), FVector2f(10.0f, 11.0f) });
		P.HeatToHeatPerShot = Linear({ FVector2f(0.0f, 1.0f) });
		P.HeatToCoolDownPerSecond = Linear({ FVector2f(0.0f, 0.0f) });
		P.bAllowFirstShotAccuracy = false;
		P.Multiplier_Aiming = Aiming;
		P.Multiplier_StandingStill = 0.8;
		P.FireDelayTimeSecs = 0.2;
		P.RecomputeRanges();
		return P;
	}

	FTunerTargetSpec MakeShotSpec(int32 ShotIndex, ETunerCompare Compare, double Target, double Tolerance)
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
		Spec.ShotIndex = ShotIndex;
		Spec.Compare = Compare;
		Spec.Target = Target;
		Spec.Tolerance = Tolerance;
		Spec.Scenario.ShotCount = ShotIndex;
		Spec.Scenario.TickDeltaSecs = 0.05;
		return Spec;
	}

	const FString AimingPath(TEXT("SpreadAngleMultiplier_Aiming"));
}

// 지표 추출과 비교·허용오차 판정.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerTargetEvaluateTest, "LyraTuner.TargetSearch.Evaluate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerTargetEvaluateTest::RunTest(const FString& Parameters)
{
	FTunerSpreadSimResult R;
	for (const double Angle : { 0.0, 1.0, 3.0, 2.0 })
	{
		FTunerShotSample& Shot = R.Shots.AddDefaulted_GetRef();
		Shot.ShotIndex = R.Shots.Num();
		Shot.FinalSpreadAngle = Angle;
	}
	R.RecoveryTimeSecs = 0.5;

	FTunerTargetSpec Spec = MakeShotSpec(3, ETunerCompare::LessEqual, 3.0, 0.0);
	FTunerMetricEval E = LyraTuner::Search::EvaluateMetric(R, Spec);
	TestTrue(TEXT("Shot 3 valid"), E.bValid);
	TestEqual(TEXT("Shot 3 value"), E.Value, 3.0);
	TestTrue(TEXT("3 <= 3 passes"), E.bPass);

	Spec.Target = 2.9;
	TestFalse(TEXT("3 <= 2.9 fails"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);
	Spec.Tolerance = 0.1;
	TestTrue(TEXT("3 <= 2.9 + 0.1 passes"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);

	Spec = MakeShotSpec(2, ETunerCompare::GreaterEqual, 1.5, 0.0);
	TestFalse(TEXT("1 >= 1.5 fails"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);
	Spec.Tolerance = 0.5;
	TestTrue(TEXT("1 >= 1.5 - 0.5 passes"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);

	Spec = MakeShotSpec(4, ETunerCompare::Approx, 2.2, 0.1);
	TestFalse(TEXT("2 ~ 2.2 +-0.1 fails"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);
	Spec.Tolerance = 0.25;
	TestTrue(TEXT("2 ~ 2.2 +-0.25 passes"), LyraTuner::Search::EvaluateMetric(R, Spec).bPass);

	Spec = MakeShotSpec(5, ETunerCompare::LessEqual, 100.0, 0.0);
	E = LyraTuner::Search::EvaluateMetric(R, Spec);
	TestFalse(TEXT("Shot 5 of 4 invalid"), E.bValid);
	TestFalse(TEXT("Invalid never passes"), E.bPass);

	Spec.Metric = ETunerSpreadMetric::MaxSpread;
	Spec.Target = 3.0;
	E = LyraTuner::Search::EvaluateMetric(R, Spec);
	TestEqual(TEXT("Max spread"), E.Value, 3.0);
	TestTrue(TEXT("Max spread passes"), E.bPass);

	Spec.Metric = ETunerSpreadMetric::RecoveryTime;
	Spec.Target = 0.4;
	E = LyraTuner::Search::EvaluateMetric(R, Spec);
	TestEqual(TEXT("Recovery value"), E.Value, 0.5);
	TestFalse(TEXT("Recovery 0.5 <= 0.4 fails"), E.bPass);

	R.RecoveryTimeSecs = -1.0;
	TestFalse(TEXT("Not recovered is invalid"), LyraTuner::Search::EvaluateMetric(R, Spec).bValid);
	return true;
}

// 합성 입력값으로 경계 찾기·이미 충족·도달 불가·≥·≈.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerTargetSearchSyntheticTest, "LyraTuner.TargetSearch.Synthetic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerTargetSearchSyntheticTest::RunTest(const FString& Parameters)
{
	auto Search = [this](double CurrentAiming, const FTunerTargetSpec& Spec) -> TOptional<FTunerSearchResult>
	{
		TValueOrError<FTunerSearchResult, FString> R =
			LyraTuner::Search::SearchParam(MakeSearchParams(CurrentAiming), AimingPath, 0.3, 1.0, Spec);
		if (R.HasError())
		{
			AddError(R.GetError());
			return {};
		}
		return R.GetValue();
	};

	// 5발째 = 4A ≤ 2.0(+0.001) → 경계 A = 0.50025 → 현재 1.0에서 내려가며 0.50.
	if (TOptional<FTunerSearchResult> R = Search(1.0, MakeShotSpec(5, ETunerCompare::LessEqual, 2.0, 1.0e-3)))
	{
		TestTrue(TEXT("LE found"), R->bFound);
		TestFalse(TEXT("LE not already satisfied"), R->bAlreadySatisfied);
		TestEqual(TEXT("LE current"), R->CurrentValue, 1.0, 1.0e-9);
		TestEqual(TEXT("LE candidate"), R->CandidateValue, 0.50, 1.0e-9);
		TestEqual(TEXT("LE before"), R->Before.Value, 4.0, 1.0e-4);
		TestTrue(TEXT("LE after passes"), R->After.bPass);
		TestEqual(TEXT("LE after"), R->After.Value, 2.0, 1.0e-3);
		TestEqual(TEXT("LE after sim shots"), R->AfterSim.Shots.Num(), 5);
	}

	// 이미 충족: 4.0 ≤ 10.
	if (TOptional<FTunerSearchResult> R = Search(1.0, MakeShotSpec(5, ETunerCompare::LessEqual, 10.0, 0.0)))
	{
		TestTrue(TEXT("Already found"), R->bFound);
		TestTrue(TEXT("Already satisfied"), R->bAlreadySatisfied);
		TestEqual(TEXT("Already candidate = current"), R->CandidateValue, 1.0, 1.0e-9);
		TestEqual(TEXT("Already one evaluation"), R->Evaluations, 1);
	}

	// 도달 불가: 4A ≤ 0.5 → 하한 0.3에서도 1.2. 가장 가까운 값은 0.3.
	if (TOptional<FTunerSearchResult> R = Search(1.0, MakeShotSpec(5, ETunerCompare::LessEqual, 0.5, 0.0)))
	{
		TestFalse(TEXT("Unreachable not found"), R->bFound);
		TestEqual(TEXT("Unreachable closest"), R->CandidateValue, 0.3, 1.0e-9);
		TestFalse(TEXT("Unreachable message"), R->Message.IsEmpty());
	}

	// ≥: 4A ≥ 3.0(-0.001) → 경계 0.74975 → 현재 0.5에서 올라가며 0.75.
	if (TOptional<FTunerSearchResult> R = Search(0.5, MakeShotSpec(5, ETunerCompare::GreaterEqual, 3.0, 1.0e-3)))
	{
		TestTrue(TEXT("GE found"), R->bFound);
		TestEqual(TEXT("GE candidate"), R->CandidateValue, 0.75, 1.0e-9);
		TestTrue(TEXT("GE after passes"), R->After.bPass);
	}

	// ≈: |4A - 2.8| ≤ 0.05 → A ∈ [0.6875, 0.7125] → 현재 0.5에 가까운 경계 0.6875 → 0.69.
	if (TOptional<FTunerSearchResult> R = Search(0.5, MakeShotSpec(5, ETunerCompare::Approx, 2.8, 0.05)))
	{
		TestTrue(TEXT("Approx found"), R->bFound);
		TestEqual(TEXT("Approx candidate"), R->CandidateValue, 0.69, 1.0e-9);
		TestTrue(TEXT("Approx after passes"), R->After.bPass);
	}

	// 모델에 없는 프로퍼티는 거부.
	TestTrue(TEXT("Unknown property rejected"), LyraTuner::Search::SearchParam(
		MakeSearchParams(1.0), TEXT("NoSuchProperty"), 0.0, 1.0, MakeShotSpec(5, ETunerCompare::LessEqual, 1.0, 0.0)).HasError());
	return true;
}

// 실제 라이플: "10발째 조준 퍼짐 ≤ 2.5°" → 5.5414 × 0.8 × A ≤ 2.5 → A ≤ 0.564 → 0.56.
// 10발째 기본 각도 5.541420°는 PIE 실측(run_20261204_214557)과 같다. 이전 모델(Tick 먼저, 8틱)은 5.975 → 0.52.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerTargetSearchRifleTest, "LyraTuner.TargetSearch.Rifle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerTargetSearchRifleTest::RunTest(const FString& Parameters)
{
	const FName StatId(TEXT("Rifle.AimingSpreadMultiplier"));
	auto Search = [this, StatId](double Target) -> TOptional<FTunerSearchResult>
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
		Spec.ShotIndex = 10;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = Target;
		TValueOrError<FTunerSearchResult, FString> R = LyraTuner::Search::SearchStatForTarget(StatId, Spec);
		if (R.HasError())
		{
			AddError(R.GetError());
			return {};
		}
		return R.GetValue();
	};

	if (TOptional<FTunerSearchResult> R = Search(2.5))
	{
		TestTrue(TEXT("StatId"), R->StatId == StatId);
		TestEqual(TEXT("Current 0.65"), R->CurrentValue, 0.65, 1.0e-4);
		TestEqual(TEXT("Before 2.882"), R->Before.Value, 2.881538, 2.0e-3);
		TestTrue(TEXT("Found"), R->bFound);
		TestEqual(TEXT("Candidate 0.56"), R->CandidateValue, 0.56, 1.0e-9);
		TestEqual(TEXT("After 2.483"), R->After.Value, 5.541420 * 0.8 * 0.56, 2.0e-3);
		AddInfo(FString::Printf(TEXT("Rifle 10th <= 2.5: %.2f -> %.2f, %.3f -> %.3f deg, %d sims. %s"),
			R->CurrentValue, R->CandidateValue, R->Before.Value, R->After.Value, R->Evaluations, *R->Message));
	}

	if (TOptional<FTunerSearchResult> R = Search(6.0))
	{
		TestTrue(TEXT("6 deg already satisfied"), R->bAlreadySatisfied);
	}

	if (TOptional<FTunerSearchResult> R = Search(0.5))
	{
		TestFalse(TEXT("0.5 deg unreachable"), R->bFound);
		TestEqual(TEXT("Unreachable closest is lower bound"), R->CandidateValue, 0.3, 1.0e-9);
	}

	// 새로 추가한 권총·정지 배율 스탯도 탐색 경로가 이어지는지.
	for (const TCHAR* Id : { TEXT("Pistol.AimingSpreadMultiplier"), TEXT("Rifle.StandingStillSpreadMultiplier"), TEXT("Pistol.StandingStillSpreadMultiplier") })
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::MaxSpread;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = 100.0;
		TValueOrError<FTunerSearchResult, FString> R = LyraTuner::Search::SearchStatForTarget(Id, Spec);
		if (TestFalse(*FString::Printf(TEXT("%s searchable"), Id), R.HasError()))
		{
			TestTrue(*FString::Printf(TEXT("%s already satisfied"), Id), R.GetValue().bAlreadySatisfied);
		}
		else
		{
			AddError(R.GetError());
		}
	}

	TestTrue(TEXT("Unknown stat rejected"), LyraTuner::Search::SearchStatForTarget(TEXT("No.Such.Stat"), FTunerTargetSpec()).HasError());
	return true;
}

#endif

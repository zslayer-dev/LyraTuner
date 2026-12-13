#include "Misc/AutomationTest.h"
#include "TunerSensitivity.h"
#include "TunerStatOps.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerSensitivityTestDetail
{
	FRichCurve MakeCurve(std::initializer_list<FVector2f> Keys)
	{
		FRichCurve Curve;
		for (const FVector2f& Key : Keys)
		{
			Curve.SetKeyInterpMode(Curve.AddKey(Key.X, Key.Y), RCIM_Linear);
		}
		return Curve;
	}

	/** 합성 입력값: spread = 1 + heat, 발당 heat 1, 초당 회복 1, delay 0.15, 첫 발 정확도 꺼짐. */
	FTunerSpreadParams MakeParams()
	{
		FTunerSpreadParams P;
		P.WeaponId = TEXT("Synthetic");
		P.HeatToSpread = MakeCurve({ FVector2f(0.0f, 1.0f), FVector2f(10.0f, 11.0f) });
		P.HeatToHeatPerShot = MakeCurve({ FVector2f(0.0f, 1.0f) });
		P.HeatToCoolDownPerSecond = MakeCurve({ FVector2f(0.0f, 1.0f) });
		P.SpreadRecoveryCooldownDelay = 0.15;
		P.bAllowFirstShotAccuracy = false;
		P.Multiplier_Aiming = 0.5;
		P.Multiplier_StandingStill = 0.8;
		P.Multiplier_Crouching = 0.6;
		P.Multiplier_JumpingOrFalling = 1.5;
		P.FireDelayTimeSecs = 0.2;
		P.RecomputeRanges();
		return P;
	}

	FTunerTargetSpec MakeSpec(ETunerSpreadMetric Metric)
	{
		FTunerTargetSpec Spec;
		Spec.Metric = Metric;
		Spec.ShotIndex = 5;
		Spec.Scenario.ShotCount = 5;
		Spec.Scenario.TickDeltaSecs = 0.05;
		// 초당 회복 1이라 5발 뒤 heat(약 4.2)가 0이 되려면 4초 이상 걸린다. 기본 3초로는 회복 시간 지표가 없다.
		Spec.Scenario.PostFireSimSecs = 10.0;
		return Spec;
	}

	const FTunerSensitivityRow* FindRow(const FTunerSensitivityReport& R, const FString& Label)
	{
		return R.Rows.FindByPredicate([&Label](const FTunerSensitivityRow& Row) { return Row.Label == Label; });
	}
}

// 합성 입력값: 배율은 선형(±10%), 앉기 배율은 이 조건에서 무관, delay는 실제 동작 0 / 수정 모드 영향 → 버그 의심.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSensitivitySyntheticTest, "LyraTuner.Sensitivity.Synthetic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSensitivitySyntheticTest::RunTest(const FString& Parameters)
{
	using namespace TunerSensitivityTestDetail;
	const TArray<TPair<FString, FString>> Paths =
	{
		{ TEXT("Aiming"), TEXT("SpreadAngleMultiplier_Aiming") },
		{ TEXT("Crouching"), TEXT("SpreadAngleMultiplier_Crouching") },
		{ TEXT("Delay"), TEXT("SpreadRecoveryCooldownDelay") },
		{ TEXT("CoolDown"), TEXT("HeatToCoolDownPerSecondCurve.EditorCurveData.Keys[0].Value") },
		{ TEXT("Unknown"), TEXT("NoSuchProperty") },
	};

	TValueOrError<FTunerSensitivityReport, FString> Spread =
		LyraTuner::Sensitivity::AnalyzeParams(MakeParams(), Paths, MakeSpec(ETunerSpreadMetric::SpreadAtShot), 0.1);
	if (Spread.HasError())
	{
		AddError(Spread.GetError());
		return false;
	}
	const FTunerSensitivityReport& S = Spread.GetValue();
	AddInfo(S.Markdown);
	if (const FTunerSensitivityRow* Aim = FindRow(S, TEXT("Aiming")); TestNotNull(TEXT("Aiming row"), Aim))
	{
		TestEqual(TEXT("Aiming -10%"), Aim->ChangeMinusPct, -10.0, 1.0e-3);
		TestEqual(TEXT("Aiming +10%"), Aim->ChangePlusPct, 10.0, 1.0e-3);
		TestTrue(TEXT("Aiming effective"), Aim->Verdict == ETunerSensitivityVerdict::Effective);
	}
	if (const FTunerSensitivityRow* Crouch = FindRow(S, TEXT("Crouching")); TestNotNull(TEXT("Crouching row"), Crouch))
	{
		TestTrue(TEXT("Crouching irrelevant when standing"), Crouch->Verdict == ETunerSensitivityVerdict::NoEffectInScenario);
	}
	TestEqual(TEXT("Unknown property skipped"), S.Skipped.Num(), 1);

	TValueOrError<FTunerSensitivityReport, FString> Recovery =
		LyraTuner::Sensitivity::AnalyzeParams(MakeParams(), Paths, MakeSpec(ETunerSpreadMetric::RecoveryTime), 0.1);
	if (TestFalse(TEXT("Recovery report"), Recovery.HasError()))
	{
		const FTunerSensitivityReport& R = Recovery.GetValue();
		AddInfo(R.Markdown);
		if (const FTunerSensitivityRow* Delay = FindRow(R, TEXT("Delay")); TestNotNull(TEXT("Delay row"), Delay))
		{
			TestEqual(TEXT("Delay no effect in Lyra actual"), Delay->ChangePlusPct, 0.0, 1.0e-6);
			TestTrue(TEXT("Delay fixed mode valid"), Delay->bFixedModeValid);
			TestTrue(TEXT("Delay matters in fixed mode"), Delay->FixedModeMaxChangePct > 1.0);
			TestTrue(TEXT("Delay flagged as suspect bug"), Delay->Verdict == ETunerSensitivityVerdict::SuspectBug);
		}
		if (const FTunerSensitivityRow* Cool = FindRow(R, TEXT("CoolDown")); TestNotNull(TEXT("CoolDown row"), Cool))
		{
			TestTrue(TEXT("Faster cooldown shortens recovery"), Cool->ChangePlusPct < 0.0);
			TestTrue(TEXT("CoolDown effective"), Cool->Verdict == ETunerSensitivityVerdict::Effective);
		}
		TestTrue(TEXT("Markdown flags bug"), R.Markdown.Contains(TEXT("버그 의심")));
	}

	TestTrue(TEXT("Bad fraction rejected"), LyraTuner::Sensitivity::AnalyzeParams(
		MakeParams(), Paths, MakeSpec(ETunerSpreadMetric::SpreadAtShot), 0.0).HasError());
	return true;
}

// 실제 라이플: 회복 시간 기준 delay는 버그 의심, 초당 감소는 영향 있음. 10발째 퍼짐 기준 조준 배율은 ±10%.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSensitivityRifleTest, "LyraTuner.Sensitivity.Rifle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSensitivityRifleTest::RunTest(const FString& Parameters)
{
	using namespace TunerSensitivityTestDetail;

	FTunerTargetSpec RecoverySpec;
	RecoverySpec.Metric = ETunerSpreadMetric::RecoveryTime;
	TValueOrError<FTunerSensitivityReport, FString> Recovery = LyraTuner::Sensitivity::AnalyzeWeapon(TEXT("Rifle"), RecoverySpec, 0.1);
	if (Recovery.HasError())
	{
		AddError(Recovery.GetError());
		return false;
	}
	const FTunerSensitivityReport& R = Recovery.GetValue();
	AddInfo(R.Markdown);
	if (const FTunerSensitivityRow* Delay = FindRow(R, TEXT("SpreadRecoveryCooldownDelay")); TestNotNull(TEXT("Delay row"), Delay))
	{
		TestTrue(TEXT("Rifle delay suspect bug"), Delay->Verdict == ETunerSensitivityVerdict::SuspectBug);
	}
	if (const FTunerSensitivityRow* Cool = FindRow(R, TEXT("Rifle.CoolDownPerSecond")); TestNotNull(TEXT("Cooldown row"), Cool))
	{
		TestTrue(TEXT("Rifle cooldown effective"), Cool->Verdict == ETunerSensitivityVerdict::Effective);
		TestTrue(TEXT("Rifle cooldown changes recovery > 5%"), FMath::Abs(Cool->ChangePlusPct) > 5.0);
	}
	TestTrue(TEXT("Multi-key heat-per-shot curve skipped"),
		R.Skipped.ContainsByPredicate([](const FString& S) { return S.StartsWith(TEXT("HeatToHeatPerShotCurve")); }));

	FTunerTargetSpec ShotSpec;
	ShotSpec.Metric = ETunerSpreadMetric::SpreadAtShot;
	ShotSpec.ShotIndex = 10;
	TValueOrError<FTunerSensitivityReport, FString> Shot = LyraTuner::Sensitivity::AnalyzeWeapon(TEXT("Rifle"), ShotSpec, 0.1);
	if (TestFalse(TEXT("Shot report"), Shot.HasError()))
	{
		AddInfo(Shot.GetValue().Markdown);
		if (const FTunerSensitivityRow* Aim = FindRow(Shot.GetValue(), TEXT("Rifle.AimingSpreadMultiplier")); TestNotNull(TEXT("Aim row"), Aim))
		{
			TestEqual(TEXT("Rifle aiming +10%"), Aim->ChangePlusPct, 10.0, 0.01);
		}
	}

	TValueOrError<double, FString> Now = LyraTuner::ReadStat(TEXT("Rifle.AimingSpreadMultiplier"));
	TestTrue(TEXT("Asset unchanged 0.65"), Now.HasValue() && FMath::IsNearlyEqual(Now.GetValue(), 0.65, 1.0e-4));
	return true;
}

#endif

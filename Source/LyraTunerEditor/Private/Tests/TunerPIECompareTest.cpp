#include "Misc/AutomationTest.h"
#include "TunerPIECompare.h"
#include "TunerPIELog.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerPIECompareTestDetail
{
	/**
	 * PIE 실측 고정 데이터: 라이플 조준 10발, 고정 60fps(Saved/LyraTuner/PIE/run_20261204_214557.csv, 12-04).
	 * 사격 직전 heat·Debug 각도, 배율 0.52, 간격 0.15s. 마지막 발 후 1.1333s에 최소 퍼짐(2.5°) 복귀.
	 */
	FTunerPIESpreadLog MakeRifleAimedLog()
	{
		const double Heats[] = { 0.0, 0.4, 0.8, 1.199999, 1.599999, 1.999999, 2.4, 2.800001, 3.200001, 3.600002 };
		const double Angles[] = { 2.5, 3.227460, 3.516705, 3.805949, 4.095194, 4.384439, 4.673685, 4.962930, 5.252175, 5.541420 };

		FTunerPIESpreadLog Log;
		Log.MapName = TEXT("UEDPIE_1_L_ShooterGym");
		Log.WeaponClass = TEXT("B_WeaponInstance_Rifle_C");
		Log.MinSpreadAngle = 2.5;
		Log.Result = TEXT("OK");
		for (int32 i = 0; i < UE_ARRAY_COUNT(Heats); ++i)
		{
			FTunerPIEShot& Shot = Log.Shots.AddDefaulted_GetRef();
			Shot.State.Frame = 426 + 9 * i;
			Shot.State.WorldTime = 2.45 + 0.15 * i;
			Shot.State.Heat = Heats[i];
			Shot.State.Angle = Angles[i];
			Shot.State.Multiplier = 0.52;
			Shot.State.FinalAngle = Angles[i] * 0.52;
			Shot.Ability = TEXT("GA_Weapon_Fire_Rifle_Auto_C");
			Shot.bIsFire = true;
		}
		// 회복 판정용 프레임(마지막 발 프레임 511, 3.8s 이후). 고정 dt 1/60.
		const double LastShot = 2.45 + 0.15 * 9;
		auto AddFrame = [&Log](int64 Frame, double Time, double Angle)
		{
			FTunerPIEFrame& F = Log.Frames.AddDefaulted_GetRef();
			F.Frame = Frame;
			F.WorldTime = Time;
			F.DeltaSecs = 1.0 / 60.0;
			F.Angle = Angle;
			F.Multiplier = 0.52;
			F.FinalAngle = Angle * 0.52;
		};
		// 첫 발 프레임 426 끝: heat 0.933333(= 1 - 4/60, 발사 → Tick), 각도 3.613120.
		AddFrame(426, 2.45, 3.613120);
		Log.Frames.Last().Heat = 0.933333;
		AddFrame(511, LastShot, 5.6);
		AddFrame(578, LastShot + 67.0 / 60.0, 2.51);
		AddFrame(579, LastShot + 68.0 / 60.0, 2.5);
		return Log;
	}
}

// PIE 실측(고정 데이터) vs 시뮬레이터: 기본 가정(발사 → Tick, 재활성화 +1틱)으로 발별 heat·각도 통과, 첫 발 프레임으로 순서 판정.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIECompareTest, "LyraTuner.PIE.Compare",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIECompareTest::RunTest(const FString& Parameters)
{
	using namespace TunerPIECompareTestDetail;

	TValueOrError<FTunerPIECompareReport, FString> Result = LyraTuner::PIE::CompareWithSim(MakeRifleAimedLog(), /*bAiming*/ true);
	if (Result.HasError())
	{
		AddError(Result.GetError());
		return false;
	}
	const FTunerPIECompareReport& R = Result.GetValue();
	AddInfo(R.Markdown);

	TestEqual(TEXT("Weapon"), R.WeaponId, FName(TEXT("Rifle")));
	TestEqual(TEXT("Rows"), R.Rows.Num(), 10);
	TestTrue(*FString::Printf(TEXT("Heat max error %.5f <= 1e-3"), R.MaxHeatError), R.MaxHeatError <= 1.0e-3);
	TestTrue(*FString::Printf(TEXT("Final max error %.5f <= 0.01"), R.MaxFinalError), R.MaxFinalError <= 0.01);
	TestTrue(TEXT("Pass"), R.bPass);
	// 순서는 첫 발 프레임 끝 heat로만 드러난다(사격 직전 heat는 두 순서가 같음).
	TestEqual(TEXT("First frame heat measured"), R.MeasuredFirstFrameHeat, 0.933333, 1.0e-6);
	TestEqual(TEXT("Fire-first prediction matches"), R.FireFirstFrameHeat, 0.933333, 1.0e-4);
	TestEqual(TEXT("Tick-first prediction differs (1.0)"), R.TickFirstFrameHeat, 1.0, 1.0e-4);
	TestEqual(TEXT("Multiplier measured = predicted"), R.MeasuredMultiplier, R.PredictedMultiplier, 1.0e-3);
	TestEqual(TEXT("Interval measured 0.15"), R.MeasuredInterval, 0.15, 1.0e-6);
	TestEqual(TEXT("Interval predicted 9 ticks"), R.PredictedInterval, 9.0 / 60.0, 1.0e-5);
	TestEqual(TEXT("Recovery measured"), R.MeasuredRecovery, 68.0 / 60.0, 1.0e-6);
	TestEqual(TEXT("Recovery predicted"), R.PredictedRecovery, 68.0 / 60.0, 1.0 / 60.0 + 1.0e-6);
	if (R.Rows.Num() == 10)
	{
		TestFalse(TEXT("First shot final not compared"), R.Rows[0].bFinalCompared);
		TestTrue(TEXT("First shot predicted first-shot accuracy"), R.Rows[0].bPredictedFirstShotAccuracy);
	}

	// 사격 1발이면 비교하지 않는다.
	FTunerPIESpreadLog One = MakeRifleAimedLog();
	One.Shots.SetNum(1);
	TestTrue(TEXT("One shot rejected"), LyraTuner::PIE::CompareWithSim(One, true).HasError());
	return true;
}

#endif

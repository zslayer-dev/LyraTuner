#include "Misc/AutomationTest.h"
#include "TunerPIECompare.h"
#include "TunerPIELog.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerPIEDelayCheckTestDetail
{
	/**
	 * 합성 기록: 라이플 비조준 10발(간격 9프레임, 고정 60fps) + 마지막 발 이후 90프레임.
	 * 회복 곡선 heat = max(0, 4 - 4k/60)라 60프레임(1.0s)에 최소 퍼짐으로 돌아온다.
	 * HeatOffset은 마지막 발 이후 앞 30프레임 heat에 더한다(곡선이 다른 경우).
	 */
	FTunerPIESpreadLog MakeLog(double HeatOffset)
	{
		FTunerPIESpreadLog Log;
		Log.MapName = TEXT("UEDPIE_1_L_LyraTunerRange");
		Log.WeaponClass = TEXT("B_WeaponInstance_Rifle_C");
		Log.MinSpreadAngle = 2.5;
		Log.Result = TEXT("OK");
		const double Dt = 1.0 / 60.0;
		for (int32 i = 0; i < 10; ++i)
		{
			FTunerPIEShot& Shot = Log.Shots.AddDefaulted_GetRef();
			Shot.State.Frame = 426 + 9 * i;
			Shot.State.WorldTime = 7.1 + 9 * Dt * i;
			Shot.State.Heat = 0.4 * i;
			Shot.State.Angle = 2.5 + 0.3 * i;
			Shot.State.Multiplier = 0.8;
			Shot.State.FinalAngle = Shot.State.Angle * 0.8;
			Shot.Ability = TEXT("GA_Weapon_Fire_Rifle_Auto_C");
			Shot.bIsFire = true;
		}
		const int64 LastFrame = Log.Shots.Last().State.Frame;
		const double LastTime = Log.Shots.Last().State.WorldTime;
		for (int32 k = 0; k <= 90; ++k)
		{
			FTunerPIEFrame& F = Log.Frames.AddDefaulted_GetRef();
			F.Frame = LastFrame + k;
			F.WorldTime = LastTime + k * Dt;
			F.DeltaSecs = Dt;
			F.Heat = FMath::Max(0.0, 4.0 - 4.0 * k / 60.0) + ((k >= 1 && k <= 30) ? HeatOffset : 0.0);
			F.Angle = F.Heat > 1.0e-6 ? 2.5 + 0.5 * F.Heat : 2.5;
			F.Multiplier = 0.8;
			F.FinalAngle = F.Angle * 0.8;
		}
		return Log;
	}
}

// delay 버그 판정: 두 회복 곡선이 같으면 재현(수정 가정 예측은 delay만큼 늦음), 다르면 재현 안 됨, 잘못된 입력 거부.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIEDelayCheckTest, "LyraTuner.PIE.DelayCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIEDelayCheckTest::RunTest(const FString& Parameters)
{
	using namespace TunerPIEDelayCheckTestDetail;
	using LyraTuner::PIE::CompareDelayRuns;

	TValueOrError<FTunerPIEDelayCheckReport, FString> Same = CompareDelayRuns(MakeLog(0.0), MakeLog(0.0), 1.0, /*bAiming*/ false);
	if (Same.HasError())
	{
		AddError(Same.GetError());
		return false;
	}
	const FTunerPIEDelayCheckReport& R = Same.GetValue();
	AddInfo(R.Markdown);
	TestEqual(TEXT("Weapon"), R.WeaponId, FName(TEXT("Rifle")));
	TestEqual(TEXT("Base delay from asset"), R.BaseDelaySecs, 0.15, 1.0e-5);
	TestEqual(TEXT("Override delay"), R.OverrideDelaySecs, 1.0);
	TestEqual(TEXT("Compared frames (after last shot)"), R.ComparedFrames, 90);
	TestEqual(TEXT("Same curves"), R.MaxRecoveryHeatDiff, 0.0);
	TestEqual(TEXT("Measured recovery 1.0s"), R.OverrideRecovery, 1.0, 1.0e-6);
	TestTrue(*FString::Printf(TEXT("Fixed-mode prediction %.4f later than measured %.4f"), R.PredictedFixedRecovery, R.OverrideRecovery),
		R.PredictedFixedRecovery > R.OverrideRecovery + 0.5);
	TestTrue(TEXT("Bug reproduced"), R.bDelayIgnored);

	TValueOrError<FTunerPIEDelayCheckReport, FString> Diff = CompareDelayRuns(MakeLog(0.0), MakeLog(0.1), 1.0, false);
	if (TestFalse(TEXT("Diff compares"), Diff.HasError()))
	{
		TestEqual(TEXT("Diff heat"), Diff.GetValue().MaxRecoveryHeatDiff, 0.1, 1.0e-6);
		TestFalse(TEXT("Not reproduced when curves differ"), Diff.GetValue().bDelayIgnored);
	}

	FTunerPIESpreadLog Fewer = MakeLog(0.0);
	Fewer.Shots.SetNum(5);
	TestTrue(TEXT("Shot count mismatch rejected"), CompareDelayRuns(MakeLog(0.0), Fewer, 1.0, false).HasError());
	FTunerPIESpreadLog Pistol = MakeLog(0.0);
	Pistol.WeaponClass = TEXT("B_WeaponInstance_Pistol_C");
	TestTrue(TEXT("Weapon mismatch rejected"), CompareDelayRuns(MakeLog(0.0), Pistol, 1.0, false).HasError());
	return true;
}

#endif

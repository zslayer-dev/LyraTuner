#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TunerPIELog.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerPIESummaryTestDetail
{
	FTunerPIEFrame MakeFrame(int64 Frame, double Time, double Dt, double Angle, double Mult = 0.52)
	{
		FTunerPIEFrame F;
		F.Frame = Frame;
		F.WorldTime = Time;
		F.DeltaSecs = Dt;
		F.Heat = Angle - 2.5;
		F.Angle = Angle;
		F.Multiplier = Mult;
		F.FinalAngle = Angle * Mult;
		return F;
	}

	FTunerPIEShot MakeShot(const FTunerPIEFrame& State, const TCHAR* Ability)
	{
		FTunerPIEShot S;
		S.State = State;
		S.Ability = Ability;
		S.bIsFire = LyraTuner::PIE::IsFireAbility(S.Ability);
		return S;
	}
}

// PIE 기록 요약: 사격 간격, 사격 아닌 어빌리티 제외, 회복 시간, 사격 없음, CSV. PIE를 띄우지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIESummaryTest, "LyraTuner.PIE.Summary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIESummaryTest::RunTest(const FString& Parameters)
{
	using namespace TunerPIESummaryTestDetail;

	// 0.1초 간격 프레임 10개(1~10), 각도: 2.5 → 사격 3발(프레임 2, 4, 7) → 프레임 9에서 최소(2.5) 복귀.
	FTunerPIESpreadLog Log;
	Log.MapName = TEXT("Synthetic");
	Log.WeaponClass = TEXT("B_WeaponInstance_Test_C");
	Log.MinSpreadAngle = 2.5;
	const double Angles[] = { 2.5, 3.0, 2.8, 3.4, 3.2, 3.0, 3.6, 3.0, 2.5, 2.5 };
	for (int32 i = 0; i < UE_ARRAY_COUNT(Angles); ++i)
	{
		Log.Frames.Add(MakeFrame(i + 1, 0.1 * (i + 1), 0.1, Angles[i]));
	}
	Log.Shots.Add(MakeShot(MakeFrame(1, 0.1, 0.0, 2.5, 0.8), TEXT("GA_ADS_C")));
	Log.Shots.Add(MakeShot(MakeFrame(2, 0.2, 0.0, 2.5), TEXT("GA_Weapon_Fire_Rifle_Auto_C")));
	Log.Shots.Add(MakeShot(MakeFrame(4, 0.4, 0.0, 2.8), TEXT("GA_Weapon_Fire_Rifle_Auto_C")));
	Log.Shots.Add(MakeShot(MakeFrame(5, 0.5, 0.0, 3.4), TEXT("GA_Weapon_AutoReload_C")));
	Log.Shots.Add(MakeShot(MakeFrame(7, 0.7, 0.0, 3.0), TEXT("GA_Weapon_Fire_Rifle_Auto_C")));
	Log.Notes.Add({ 1, TEXT("start, with comma") });
	Log.Result = TEXT("OK");

	const FTunerPIESpreadSummary S = LyraTuner::PIE::Summarize(Log);
	TestEqual(TEXT("Fire shots (ADS·reload excluded)"), S.FireShotCount, 3);
	TestEqual(TEXT("Interval mean"), S.FireIntervalMean, 0.25, 1.0e-9);
	TestEqual(TEXT("Interval min"), S.FireIntervalMin, 0.2, 1.0e-9);
	TestEqual(TEXT("Interval max"), S.FireIntervalMax, 0.3, 1.0e-9);
	TestEqual(TEXT("Frame dt mean"), S.FrameDeltaMean, 0.1, 1.0e-9);
	TestEqual(TEXT("Fire multiplier (first fire shot)"), S.FireMultiplier, 0.52, 1.0e-9);
	TestEqual(TEXT("Max shot final angle"), S.MaxShotFinalAngle, 3.0 * 0.52, 1.0e-9);
	TestEqual(TEXT("Recovery from last shot (0.7 → 0.9)"), S.RecoveryTimeSecs, 0.2, 1.0e-9);

	// 사격 시작 프레임 이전의 사격 어빌리티(장착 직후 등)는 세지 않는다.
	FTunerPIESpreadLog Late = Log;
	Late.FireStartFrame = 3;
	TestEqual(TEXT("FireStartFrame excludes frame 2 shot"), LyraTuner::PIE::CountFireShots(Late), 2);
	TestEqual(TEXT("FireStartFrame summary count"), LyraTuner::PIE::Summarize(Late).FireShotCount, 2);

	// 사격 없음.
	FTunerPIESpreadLog Empty = Log;
	Empty.Shots.Reset();
	const FTunerPIESpreadSummary E = LyraTuner::PIE::Summarize(Empty);
	TestEqual(TEXT("No shots: count"), E.FireShotCount, 0);
	TestEqual(TEXT("No shots: recovery -1"), E.RecoveryTimeSecs, -1.0);
	TestEqual(TEXT("No shots: interval 0"), E.FireIntervalMean, 0.0);

	// 회복 못 함.
	FTunerPIESpreadLog NoRecover = Log;
	NoRecover.Frames.SetNum(8);
	TestEqual(TEXT("No recovery: -1"), LyraTuner::PIE::Summarize(NoRecover).RecoveryTimeSecs, -1.0);

	// CSV: 요약 주석 1 + 헤더 1 + 메모 1 + 사격 5 + 프레임 10 + END 1 = 19줄, 같은 프레임은 INFO → S → F.
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("LyraTuner_PIESummaryTest.csv"));
	if (TestFalse(TEXT("CSV written"), LyraTuner::PIE::WriteCsv(Log, Path).HasError()))
	{
		TArray<FString> Lines;
		// 마지막 줄바꿈 뒤 빈 줄은 센지 않는다.
		FFileHelper::LoadFileToStringArrayWithPredicate(Lines, *Path, [](const FString& Line) { return !Line.IsEmpty(); });
		TestEqual(TEXT("CSV line count"), Lines.Num(), 19);
		if (Lines.Num() == 19)
		{
			TestTrue(TEXT("Summary comment"), Lines[0].StartsWith(TEXT("# ")) && !Lines[0].Contains(TEXT(",")));
			TestEqual(TEXT("Header"), Lines[1], FString(TEXT("Kind,Frame,WorldTime,Delta,Heat,Angle,Mult,Final,Pitch,Yaw,Note")));
			TestTrue(TEXT("Frame 1 INFO first (comma escaped)"), Lines[2].StartsWith(TEXT("INFO,1,")) && Lines[2].EndsWith(TEXT("start; with comma")));
			TestTrue(TEXT("Frame 1 S then F"), Lines[3].StartsWith(TEXT("S,1,")) && Lines[4].StartsWith(TEXT("F,1,")));
			TestEqual(TEXT("END"), Lines.Last(), FString(TEXT("END,OK")));
		}
		IFileManager::Get().Delete(*Path);
	}
	return true;
}

#endif

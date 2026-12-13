#include "Misc/AutomationTest.h"
#include "PIE/TunerPIERecoilCompare.h"
#include "TunerPIEDriver.h"
#include "TunerRecoilSimInternal.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.7 S4 반동 PIE 비교 테스트. 기록은 시뮬로 합성한다(라이플 첫 값과 같은 파라미터, 60fps, 9틱 간격 10발).
 * 기준 조준은 pitch 2, yaw 30(0이 아닌 값으로 기준 빼기 확인).
 */
namespace LyraTunerPIERecoilTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr double Dt = 1.0 / 60.0;
	constexpr double BasePitch = 2.0;
	constexpr double BaseYaw = 30.0;
	constexpr int64 StartFrame = 1000;
	constexpr double StartTime = 50.0;

	FTunerRecoilParams RifleParams()
	{
		FTunerRecoilParams P;
		P.VerticalKickDeg = 0.45f;
		P.HorizontalKickDeg = 0.2f;
		P.FirstShotScale = 1.3f;
		P.RecoveryDelay = 0.15f;
		P.RecoveryRateDegPerSec = 10.0f;
		P.PatternSeed = 7;
		return P;
	}

	/**
	 * 시뮬과 똑같이 움직인 PIE 기록(클라 사격·프레임, 서버 사격 8프레임 늦게). 회복 뒤 30프레임 더.
	 * bServerFrameLag면 서버 조준 = 발사 2틱 전 끝 누적(회복 1프레임 늦게 반영, S6.5 실측 모양).
	 */
	FTunerPIESpreadLog MakeLog(const FTunerRecoilParams& P, int32 ShotCount = 10, int32 TicksPerShot = 9, bool bServerFrameLag = false)
	{
		const TArray<double> Times = LyraTuner::RecoilInternal::MakeShotTimes(ShotCount, TicksPerShot, Dt);
		TArray<FVector2D> Accum;
		const FTunerRecoilSimResult Sim = LyraTuner::RecoilInternal::Simulate(P, Times, Dt, &Accum);

		FTunerPIESpreadLog Log;
		Log.FireStartFrame = StartFrame;
		Log.VolleyStartFrames = { StartFrame };
		for (int32 Tick = 0; Tick < Accum.Num() + 30; ++Tick)
		{
			const FVector2D A = Accum.IsValidIndex(Tick) ? Accum[Tick] : FVector2D::ZeroVector;
			FTunerPIEFrame& F = Log.Frames.AddDefaulted_GetRef();
			F.Frame = StartFrame + Tick;
			F.WorldTime = StartTime + Tick * Dt;
			F.DeltaSecs = Dt;
			F.ControlPitch = BasePitch + A.X;
			F.ControlYaw = BaseYaw + A.Y;
			F.bHasControl = true;
		}
		for (const FTunerRecoilShot& Shot : Sim.Shots)
		{
			const int64 Tick = FMath::RoundToInt64(Shot.TimeSecs / Dt);
			FTunerPIEShot& S = Log.Shots.AddDefaulted_GetRef();
			S.State.Frame = StartFrame + Tick;
			S.State.WorldTime = StartTime + Tick * Dt;
			S.State.ControlPitch = BasePitch + Shot.PreAccumPitch;
			S.State.ControlYaw = BaseYaw + Shot.PreAccumYaw;
			S.State.bHasControl = true;
			S.bIsFire = true;
			S.Ability = TEXT("GA_Weapon_Fire_Rifle_Auto_C");
			FTunerPIEServerShot& V = Log.ServerShots.AddDefaulted_GetRef();
			V.Frame = S.State.Frame + 8;
			V.ControlPitch = S.State.ControlPitch;
			V.ControlYaw = S.State.ControlYaw;
			if (bServerFrameLag && Accum.IsValidIndex(Tick - 2))
			{
				V.ControlPitch = BasePitch + Accum[Tick - 2].X;
				V.ControlYaw = BaseYaw + Accum[Tick - 2].Y;
			}
			V.Ability = S.Ability;
		}
		return Log;
	}
}

// 시뮬대로 움직인 기록: 발별·궤적·회복 모두 통과, 서버도 비교, 첫 발 킥 = 0.45 × 1.3
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilMatchTest, "LyraTuner.PIE.Recoil.MatchesSim", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilMatchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(MakeLog(RifleParams()), RifleParams(), TEXT("/Test/CP"), 1);
	if (!TestTrue(TEXT("compared"), R.HasValue()))
	{
		return false;
	}
	const FTunerPIERecoilReport& Rep = R.GetValue();
	TestEqual(TEXT("10 rows"), Rep.Rows.Num(), 10);
	TestTrue(TEXT("server compared"), Rep.bServerCompared);
	TestTrue(TEXT("shots pass"), Rep.bShotsPass);
	TestTrue(TEXT("trajectory pass"), Rep.bTrajectoryPass);
	TestTrue(TEXT("recovery pass"), Rep.bRecoveryPass);
	TestTrue(TEXT("pass"), Rep.bPass);
	TestEqual(TEXT("first kick 0.585"), Rep.MeasuredFirstKickDeg, 0.585, 1e-5);
	TestEqual(TEXT("row 1 is baseline 0"), Rep.Rows[0].ClientPitch, 0.0, 1e-9);
	TestTrue(TEXT("recovered"), Rep.MeasuredRecoverySecs > 0.0);
	TestEqual(TEXT("recovery same as sim"), Rep.MeasuredRecoverySecs, Rep.SimRecoverySecs, Dt * 1.01);
	return true;
}

// 실패 경로: 5발째 클라 pitch 0.02° 어긋남 -> 그 발 불일치, 전체 불일치. 서버만 어긋나도 불일치
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilMismatchTest, "LyraTuner.PIE.Recoil.DetectsMismatch", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilMismatchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	FTunerPIESpreadLog Log = MakeLog(RifleParams());
	Log.Shots[4].State.ControlPitch += 0.02;
	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(Log, RifleParams(), TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("compared"), R.HasValue()))
	{
		TestFalse(TEXT("shot 5 flagged"), R.GetValue().Rows[4].bPass);
		TestTrue(TEXT("shot 4 ok"), R.GetValue().Rows[3].bPass);
		TestFalse(TEXT("overall mismatch"), R.GetValue().bPass);
		TestEqual(TEXT("max error 0.02"), R.GetValue().MaxShotErrorDeg, 0.02, 1e-6);
	}

	FTunerPIESpreadLog ServerOff = MakeLog(RifleParams());
	ServerOff.ServerShots[7].ControlYaw += 0.02;
	const TValueOrError<FTunerPIERecoilReport, FString> S = LyraTuner::PIE::CompareRecoil(ServerOff, RifleParams(), TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("server compared"), S.HasValue()))
	{
		TestFalse(TEXT("server yaw off -> mismatch"), S.GetValue().bShotsPass);
	}

	// 다른 값(승인 전 값)으로 예측하면 불일치: 0.45로 움직인 기록을 0.24로 예측
	FTunerRecoilParams Other = RifleParams();
	Other.VerticalKickDeg = 0.24f;
	const TValueOrError<FTunerPIERecoilReport, FString> O = LyraTuner::PIE::CompareRecoil(MakeLog(RifleParams()), Other, TEXT("/Test/CP"), 2);
	TestTrue(TEXT("other params -> mismatch"), O.HasValue() && !O.GetValue().bPass);
	return true;
}

// 실패 경로: 사격 0발, 컨트롤 회전 없음, 첫 발 뒤 프레임 없음 -> 오류. 서버 사격이 모자라면 서버 비교 안 함(클라만)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilMissingDataTest, "LyraTuner.PIE.Recoil.RejectsMissingData", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilMissingDataTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	FTunerPIESpreadLog NoShots = MakeLog(RifleParams());
	NoShots.Shots.Reset();
	TestTrue(TEXT("no shots -> error"), LyraTuner::PIE::CompareRecoil(NoShots, RifleParams(), TEXT("/Test/CP"), 1).HasError());

	FTunerPIESpreadLog NoControl = MakeLog(RifleParams());
	NoControl.Shots[2].State.bHasControl = false;
	TestTrue(TEXT("no control rotation -> error"), LyraTuner::PIE::CompareRecoil(NoControl, RifleParams(), TEXT("/Test/CP"), 1).HasError());

	FTunerPIESpreadLog NoFrames = MakeLog(RifleParams());
	NoFrames.Frames.Reset();
	TestTrue(TEXT("no frames -> error"), LyraTuner::PIE::CompareRecoil(NoFrames, RifleParams(), TEXT("/Test/CP"), 1).HasError());

	// 연사 시작 전 서버 사격(이전 연사·사람 클릭)은 세지 않는다 -> 개수가 같아 서버도 비교
	FTunerPIESpreadLog EarlyServer = MakeLog(RifleParams());
	FTunerPIEServerShot Early = EarlyServer.ServerShots[0];
	Early.Frame = StartFrame - 5;
	Early.ControlPitch += 3.0;
	EarlyServer.ServerShots.Insert(Early, 0);
	const TValueOrError<FTunerPIERecoilReport, FString> E = LyraTuner::PIE::CompareRecoil(EarlyServer, RifleParams(), TEXT("/Test/CP"), 1);
	TestTrue(TEXT("server shot before fire start ignored"), E.HasValue() && E.GetValue().bServerCompared && E.GetValue().bShotsPass);

	// 서버 사격이 더 많으면(연사 안) 짝을 확신할 수 없어 서버 비교 안 함
	FTunerPIESpreadLog ExtraServer = MakeLog(RifleParams());
	const FTunerPIEServerShot Extra = ExtraServer.ServerShots.Last(); // 같은 배열 원소 참조로 Add하면 TArray 검사에 걸림(복사)
	ExtraServer.ServerShots.Add(Extra);
	const TValueOrError<FTunerPIERecoilReport, FString> X = LyraTuner::PIE::CompareRecoil(ExtraServer, RifleParams(), TEXT("/Test/CP"), 1);
	TestTrue(TEXT("extra server shot -> not compared"), X.HasValue() && !X.GetValue().bServerCompared);

	FTunerPIESpreadLog FewServer = MakeLog(RifleParams());
	FewServer.ServerShots.SetNum(9);
	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(FewServer, RifleParams(), TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("few server shots still compared"), R.HasValue()))
	{
		TestFalse(TEXT("server not compared"), R.GetValue().bServerCompared);
		TestTrue(TEXT("client still passes"), R.GetValue().bShotsPass);
		TestTrue(TEXT("markdown says why"), R.GetValue().Markdown.Contains(TEXT("서버 비교 안 함")));
	}
	return true;
}

// 실패 경로: 회복이 덜 되어 0.05° 남으면 회복 불통과(남은 반동), 발별은 통과
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilRecoveryTest, "LyraTuner.PIE.Recoil.RecoveryResidual", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilRecoveryTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	FTunerPIESpreadLog Log = MakeLog(RifleParams());
	const int64 LastShotFrame = Log.Shots.Last().State.Frame;
	for (FTunerPIEFrame& F : Log.Frames)
	{
		if (F.Frame > LastShotFrame + 20 && F.ControlPitch < BasePitch + 0.05)
		{
			F.ControlPitch = BasePitch + 0.05;
		}
	}
	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(Log, RifleParams(), TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("compared"), R.HasValue()))
	{
		TestTrue(TEXT("shots pass"), R.GetValue().bShotsPass);
		TestFalse(TEXT("recovery fails"), R.GetValue().bRecoveryPass);
		TestEqual(TEXT("residual 0.05"), R.GetValue().ResidualPitchDeg, 0.05, 1e-6);
		TestEqual(TEXT("never returned"), R.GetValue().MeasuredRecoverySecs, -1.0);
	}
	return true;
}

// 골든: PIE 실측(12-10 run_20261210_165713, 라이플 조준 10발, 데디 서버, 60fps, 시뮬 = 클라 = 서버 PASS)의 클라 킥 직전 누적 반동과 회복 시간.
// 시뮬·런타임 수식이 바뀌면 PIE 없이 여기서 잡힌다. 값은 _recoil_shots.csv의 ClientPitch·ClientYaw(소수 6자리).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilGoldenTest, "LyraTuner.PIE.Recoil.RifleGolden", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilGoldenTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	const double PiePitch[] = { 0.0, 0.585, 1.035, 1.485, 1.935, 2.385, 2.835, 3.285, 3.735, 4.185 };
	const double PieYaw[] = { 0.0, 0.143134, 0.289715, 0.439384, 0.252946, 0.059168, 0.078285, 0.155397, -0.044096, 0.132999 };
	constexpr double PieRecoverySecs = 0.616667;
	const FTunerRecoilSimResult Sim = LyraTuner::RecoilInternal::Simulate(RifleParams(), LyraTuner::RecoilInternal::MakeShotTimes(10, 9, Dt), Dt);
	if (!TestEqual(TEXT("10 shots"), Sim.Shots.Num(), 10))
	{
		return false;
	}
	for (int32 i = 0; i < 10; ++i)
	{
		TestEqual(FString::Printf(TEXT("shot %d pitch"), i + 1), Sim.Shots[i].PreAccumPitch, PiePitch[i], 1e-5);
		TestEqual(FString::Printf(TEXT("shot %d yaw"), i + 1), Sim.Shots[i].PreAccumYaw, PieYaw[i], 1e-5);
	}
	TestEqual(TEXT("recovery"), Sim.RecoveryTimeSecs, PieRecoverySecs, 1e-5);
	return true;
}

// 표시 스탯: 라이플 비교 실행에 라이플 반동 스탯은 허용, 없는 스탯은 거부. 다른 무기(권총) 반동 스탯 거부는 TunerPIEVolleyTest
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilDisplayStatTest, "LyraTuner.PIE.Recoil.DisplayStat", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilDisplayStatTest::RunTest(const FString& Parameters)
{
	using namespace LyraTuner::PIE;
	const TValueOrError<FTunerPIERunSpec, FString> Ok = MakeComparisonRunSpec(TEXT("Rifle"), 10, true, TEXT("Rifle.RecoilVerticalKick"));
	TestTrue(FString::Printf(TEXT("rifle recoil stat accepted (%s)"), Ok.HasError() ? *Ok.GetError() : TEXT("")), Ok.HasValue());
	TestTrue(TEXT("unknown stat rejected"), MakeComparisonRunSpec(TEXT("Rifle"), 10, true, TEXT("Rifle.NoSuchRecoil")).HasError());
	return true;
}

// 골든(v0.7 S6.5): BurstPistol 3점사 ×3(run_20261211_164558, 데디 서버, 60fps, 점사·반동 PASS, 클라 = 시뮬 0.0000°).
// 점사 안 간격 8틱 > 회복 지연 6틱이라 점사 안에서도 회복이 돈다. 발사 틱은 실측(0, 8, 16, 36, 44, 52, 72, 80, 88).
// 손계산: 2발째 직전 = 1.5 - 15°/s × 1/60 × 1.5 / |(1.5, 0.250256)| = 1.253408(회복 1프레임, 발사 프레임 회복 없음).
// S6.5 전 런타임(회복 -> 점사 킥)은 1.006817이었다(run_20261211_154622).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilBurstGoldenTest, "LyraTuner.PIE.Recoil.BurstPistolGolden", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilBurstGoldenTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	FTunerRecoilParams P;
	P.VerticalKickDeg = 1.5f;
	P.HorizontalKickDeg = 0.3f;
	P.FirstShotScale = 1.0f;
	P.RecoveryDelay = 0.1f;
	P.RecoveryRateDegPerSec = 15.0f;
	P.PatternSeed = 11;

	const int32 ShotTicks[] = { 0, 8, 16, 36, 44, 52, 72, 80, 88 };
	const double PiePitch[] = { 0.0, 1.253408, 2.506159, 0.762431, 2.012650, 3.262684, 1.514592, 2.764959, 4.015272 };
	const double PieYaw[] = { 0.0, 0.209115, 0.374875, 0.047435, 0.084268, -0.053194, 0.051928, 0.149776, 0.201205 };
	constexpr double PieRecoverySecs = 0.483333;
	TArray<double> Times;
	for (const int32 Tick : ShotTicks)
	{
		Times.Add(Tick * Dt);
	}
	const FTunerRecoilSimResult Sim = LyraTuner::RecoilInternal::Simulate(P, Times, Dt);
	if (!TestEqual(TEXT("9 shots"), Sim.Shots.Num(), 9))
	{
		return false;
	}
	const double FirstKickLen = FVector2D(1.5, 0.250256).Size();
	TestEqual(TEXT("hand calc shot 2"), Sim.Shots[1].PreAccumPitch, 1.5 - 15.0 * Dt * 1.5 / FirstKickLen, 1e-5);
	for (int32 i = 0; i < 9; ++i)
	{
		TestEqual(FString::Printf(TEXT("shot %d pitch"), i + 1), Sim.Shots[i].PreAccumPitch, PiePitch[i], 1e-5);
		TestEqual(FString::Printf(TEXT("shot %d yaw"), i + 1), Sim.Shots[i].PreAccumYaw, PieYaw[i], 1e-5);
	}
	TestEqual(TEXT("recovery"), Sim.RecoveryTimeSecs, PieRecoverySecs, 1e-5);
	return true;
}

// 서버 1프레임 지연(v0.7 S6.5): 권총 값(지연 0.1 < 간격 10틱)이라 발 사이에 회복이 돈다. 서버 조준 = 발사 2틱 전 끝 누적이면
// 킥 직전 값과는 회복 1프레임(15°/s × 1/60 ≈ 0.25°)만큼 다르지만 허용해 통과, 표에 "1프레임 늦음".
// 실패 경로: 서버가 두 값 어디에도 0.02° 어긋나면 불일치.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilServerLagTest, "LyraTuner.PIE.Recoil.ServerFrameLag", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilServerLagTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	FTunerRecoilParams P;
	P.VerticalKickDeg = 1.2f;
	P.HorizontalKickDeg = 0.3f;
	P.FirstShotScale = 1.0f;
	P.RecoveryDelay = 0.1f;
	P.RecoveryRateDegPerSec = 15.0f;
	P.PatternSeed = 11;

	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(MakeLog(P, 10, 10, true), P, TEXT("/Test/CP"), 1);
	if (!TestTrue(TEXT("compared"), R.HasValue()))
	{
		return false;
	}
	const FTunerPIERecoilReport& Rep = R.GetValue();
	TestTrue(TEXT("server compared"), Rep.bServerCompared);
	TestTrue(TEXT("lagged server allowed -> pass"), Rep.bPass);
	TestEqual(TEXT("shots 2..10 lagged"), Rep.ServerLagShotCount, 9);
	TestFalse(TEXT("shot 1 not lagged"), Rep.Rows[0].bServerFrameLag);
	TestTrue(TEXT("shot 2 lagged"), Rep.Rows[1].bServerFrameLag);
	TestTrue(TEXT("lag is about one frame of recovery"), Rep.Rows[1].ServerPitch - Rep.Rows[1].SimPitch > 0.2);
	TestTrue(TEXT("markdown marks lag"), Rep.Markdown.Contains(TEXT("1프레임 늦음")));

	// 지연 없는 기록(서버 = 킥 직전)도 그대로 통과, 지연 표시 없음
	const TValueOrError<FTunerPIERecoilReport, FString> Exact = LyraTuner::PIE::CompareRecoil(MakeLog(P, 10, 10, false), P, TEXT("/Test/CP"), 1);
	TestTrue(TEXT("exact server pass, no lag rows"), Exact.HasValue() && Exact.GetValue().bPass && Exact.GetValue().ServerLagShotCount == 0);

	FTunerPIESpreadLog Off = MakeLog(P, 10, 10, true);
	Off.ServerShots[4].ControlPitch += 0.02;
	const TValueOrError<FTunerPIERecoilReport, FString> O = LyraTuner::PIE::CompareRecoil(Off, P, TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("off compared"), O.HasValue()))
	{
		TestFalse(TEXT("shot 5 off both -> mismatch"), O.GetValue().Rows[4].bPass);
		TestFalse(TEXT("overall mismatch"), O.GetValue().bPass);
	}

	// 실패 경로(N3): 간격 1틱이면 2틱 전 끝 누적은 직전 킥 전 값 -> 서버가 한 발 통째로 늦어도 허용하지 않음
	const TValueOrError<FTunerPIERecoilReport, FString> Fast = LyraTuner::PIE::CompareRecoil(MakeLog(P, 5, 1, true), P, TEXT("/Test/CP"), 1);
	if (TestTrue(TEXT("fast compared"), Fast.HasValue()))
	{
		TestEqual(TEXT("1-tick interval: no lag allowance"), Fast.GetValue().ServerLagShotCount, 0);
		TestFalse(TEXT("1-tick interval: whole-shot lag -> mismatch"), Fast.GetValue().bShotsPass);
	}
	return true;
}

// 서버 같은 프레임 킥 뒤(v0.7 영상 12-12 실측): 서버가 이동 RPC를 사격 RPC보다 먼저 처리해 6발째 서버 조준 = 6발 틱 끝(킥 직후) 누적.
// 허용해 통과, 표에 "같은 프레임 킥 뒤". 실패 경로: 두 발 뒤 값(한 발 넘게 이름)은 불일치, 간격 1틱이면 허용 안 함.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERecoilServerSameFrameTest, "LyraTuner.PIE.Recoil.ServerSameFrameKick", LyraTunerPIERecoilTest::Flags)
bool FTunerPIERecoilServerSameFrameTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerPIERecoilTest;
	// 발 틱 끝 클라 조준을 서버 n발째에 넣는다(MakeLog의 Frames 인덱스 = 틱).
	auto SetServerToFrameEnd = [](FTunerPIESpreadLog& Log, int32 ServerIndex, int32 ShotIndex)
	{
		const FTunerPIEFrame& F = Log.Frames[static_cast<int32>(Log.Shots[ShotIndex].State.Frame - StartFrame)];
		Log.ServerShots[ServerIndex].ControlPitch = F.ControlPitch;
		Log.ServerShots[ServerIndex].ControlYaw = F.ControlYaw;
	};

	FTunerPIESpreadLog Log = MakeLog(RifleParams());
	SetServerToFrameEnd(Log, 5, 5);
	const TValueOrError<FTunerPIERecoilReport, FString> R = LyraTuner::PIE::CompareRecoil(Log, RifleParams(), TEXT("/Test/CP"), 2);
	if (!TestTrue(TEXT("compared"), R.HasValue()))
	{
		return false;
	}
	const FTunerPIERecoilReport& Rep = R.GetValue();
	TestTrue(TEXT("server compared"), Rep.bServerCompared);
	TestTrue(TEXT("same-frame post-kick server allowed -> pass"), Rep.bPass);
	TestEqual(TEXT("one same-frame row"), Rep.ServerSameFrameShotCount, 1);
	TestTrue(TEXT("shot 6 marked"), Rep.Rows[5].bServerSameFrameKick);
	TestFalse(TEXT("shot 6 not lag"), Rep.Rows[5].bServerFrameLag);
	TestTrue(TEXT("post-kick differs from pre-kick by a kick"), Rep.Rows[5].ServerPitch - Rep.Rows[5].SimPitch > 0.3);
	TestTrue(TEXT("markdown marks same frame"), Rep.Markdown.Contains(TEXT("같은 프레임 킥 뒤")));

	// 실패 경로 1: 6발째 서버 = 7발 틱 끝(킥 두 번 뒤) -> 불일치
	FTunerPIESpreadLog Early = MakeLog(RifleParams());
	SetServerToFrameEnd(Early, 5, 6);
	const TValueOrError<FTunerPIERecoilReport, FString> E = LyraTuner::PIE::CompareRecoil(Early, RifleParams(), TEXT("/Test/CP"), 2);
	if (TestTrue(TEXT("early compared"), E.HasValue()))
	{
		TestFalse(TEXT("two kicks early -> mismatch"), E.GetValue().bPass);
		TestEqual(TEXT("not counted as same frame"), E.GetValue().ServerSameFrameShotCount, 0);
	}

	// 실패 경로 2: 간격 1틱이면 발 틱 끝 = 다음 발 킥 전이라 한 발 통째로 이른 것과 구별 못 함 -> 허용 안 함
	FTunerPIESpreadLog Fast = MakeLog(RifleParams(), 5, 1);
	SetServerToFrameEnd(Fast, 2, 2);
	const TValueOrError<FTunerPIERecoilReport, FString> F = LyraTuner::PIE::CompareRecoil(Fast, RifleParams(), TEXT("/Test/CP"), 2);
	if (TestTrue(TEXT("fast compared"), F.HasValue()))
	{
		TestEqual(TEXT("1-tick interval: no same-frame allowance"), F.GetValue().ServerSameFrameShotCount, 0);
		TestFalse(TEXT("1-tick interval: mismatch"), F.GetValue().bShotsPass);
	}
	return true;
}

#endif

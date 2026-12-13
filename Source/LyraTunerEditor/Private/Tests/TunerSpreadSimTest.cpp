#include "Misc/AutomationTest.h"
#include "TunerSpreadSim.h"

#if WITH_DEV_AUTOMATION_TESTS

// 무기 CDO에서 탄퍼짐 입력값을 읽어 2026-12-03에 에디터에서 MCP로 읽어 확인한 무기별 탄퍼짐 값과 비교한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimReadParamsTest, "LyraTuner.SpreadSim.ReadParams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimReadParamsTest::RunTest(const FString& Parameters)
{
	constexpr double Tol = 1.0e-4;

	// 생성 무기(v0.6 S5)는 제외하고 Lyra 무기만 센다.
	TestEqual(TEXT("Supported Lyra weapons"), LyraTuner::Spread::GetSupportedWeapons().FilterByPredicate(
		[](FName Id) { return !LyraTuner::Spread::IsGeneratedWeapon(Id); }).Num(), 2);
	TestTrue(TEXT("Unknown weapon rejected"), LyraTuner::Spread::ReadSpreadParams(TEXT("NoSuchWeapon")).HasError());

	// 라이플
	{
		TValueOrError<FTunerSpreadParams, FString> Read = LyraTuner::Spread::ReadSpreadParams(TEXT("Rifle"));
		if (!TestFalse(TEXT("Rifle read ok"), Read.HasError()))
		{
			AddError(Read.GetError());
			return false;
		}
		const FTunerSpreadParams& P = Read.GetValue();
		TestEqual(TEXT("Rifle Aiming"), P.Multiplier_Aiming, 0.65, Tol);
		TestEqual(TEXT("Rifle StandingStill"), P.Multiplier_StandingStill, 0.8, Tol);
		TestEqual(TEXT("Rifle Crouching"), P.Multiplier_Crouching, 0.6, Tol);
		TestEqual(TEXT("Rifle JumpingOrFalling"), P.Multiplier_JumpingOrFalling, 1.6, Tol);
		TestEqual(TEXT("Rifle delay"), P.SpreadRecoveryCooldownDelay, 0.15, Tol);
		TestTrue(TEXT("Rifle first shot accuracy"), P.bAllowFirstShotAccuracy);
		TestEqual(TEXT("Rifle FireDelayTimeSecs"), P.FireDelayTimeSecs, 0.12, Tol);
		TestEqual(TEXT("Rifle MinHeat"), P.MinHeat, 0.0, Tol);
		TestEqual(TEXT("Rifle MaxHeat"), P.MaxHeat, 12.0, Tol);
		TestEqual(TEXT("Rifle MinSpread"), P.MinSpread, 2.5, Tol);
		// heat 6: 0.0854→3 와 7→8 사이 선형 보간.
		const double Expected6 = 3.0 + (6.0 - 0.085442543) / (7.0 - 0.085442543) * 5.0;
		TestEqual(TEXT("Rifle HeatToSpread(6)"), static_cast<double>(P.HeatToSpread.Eval(6.0f)), Expected6, 1.0e-3);
		TestEqual(TEXT("Rifle HeatPerShot(4.5)"), static_cast<double>(P.HeatToHeatPerShot.Eval(4.5f)), 1.125, 1.0e-3);
		TestEqual(TEXT("Rifle CoolDown(3)"), static_cast<double>(P.HeatToCoolDownPerSecond.Eval(3.0f)), 4.0, 1.0e-3);
	}

	// 권총
	{
		TValueOrError<FTunerSpreadParams, FString> Read = LyraTuner::Spread::ReadSpreadParams(TEXT("Pistol"));
		if (!TestFalse(TEXT("Pistol read ok"), Read.HasError()))
		{
			AddError(Read.GetError());
			return false;
		}
		const FTunerSpreadParams& P = Read.GetValue();
		TestEqual(TEXT("Pistol Aiming"), P.Multiplier_Aiming, 0.65, Tol);
		TestEqual(TEXT("Pistol StandingStill"), P.Multiplier_StandingStill, 0.9, Tol);
		TestEqual(TEXT("Pistol delay"), P.SpreadRecoveryCooldownDelay, 0.2, Tol);
		TestEqual(TEXT("Pistol FireDelayTimeSecs"), P.FireDelayTimeSecs, 0.12, Tol);
		TestEqual(TEXT("Pistol MaxHeat"), P.MaxHeat, 8.0, Tol);
		TestEqual(TEXT("Pistol HeatToSpread(4)"), static_cast<double>(P.HeatToSpread.Eval(4.0f)), 7.25, 1.0e-3);
		TestEqual(TEXT("Pistol HeatPerShot"), static_cast<double>(P.HeatToHeatPerShot.Eval(0.0f)), 12.0, 1.0e-3);
	}

	// 시뮬레이션 기본 동작 확인(정답 비교는 작업 2): 라이플 조준·정지, 기본 간격.
	{
		const FTunerSpreadParams P = LyraTuner::Spread::ReadSpreadParams(TEXT("Rifle")).GetValue();
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, FTunerFireScenario());
		TestEqual(TEXT("Sim shot count"), R.Shots.Num(), 10);
		if (R.Shots.Num() == 10)
		{
			TestTrue(TEXT("First shot accurate"), R.Shots[0].bFirstShotAccuracy);
			TestEqual(TEXT("First shot angle 0"), R.Shots[0].FinalSpreadAngle, 0.0, Tol);
			TestTrue(TEXT("10th shot spreads more than 2nd"), R.Shots[9].FinalSpreadAngle > R.Shots[1].FinalSpreadAngle);
			AddInfo(FString::Printf(TEXT("Rifle 10th shot: heat %.3f, base %.3f, final %.3f deg, interval %.3fs, recovery %.3fs"),
				R.Shots[9].Heat, R.Shots[9].BaseSpreadAngle, R.Shots[9].FinalSpreadAngle, R.FireIntervalSecs, R.RecoveryTimeSecs));
		}
		TestTrue(TEXT("Recovered"), R.RecoveryTimeSecs > 0.0);
		TestFalse(TEXT("Assumptions listed"), R.Assumptions.IsEmpty());
	}

	return true;
}

namespace
{
	struct FCurveKeyInit
	{
		float Time;
		float Value;
	};

	/** 선형 키만으로 커브를 만든다. Keys = {{time, value}, ...}. */
	FRichCurve MakeLinearCurve(std::initializer_list<FCurveKeyInit> Keys)
	{
		FRichCurve Curve;
		for (const FCurveKeyInit& Key : Keys)
		{
			Curve.SetKeyInterpMode(Curve.AddKey(Key.Time, Key.Value), RCIM_Linear);
		}
		return Curve;
	}

	/**
	 * 손계산용 합성 입력값.
	 * spread = 1 + heat (heat 0~10), 발당 heat 1, 초당 회복 CoolDown, delay 0, 첫 발 정확도 꺼짐,
	 * 조준 배율 0.5, 정지 배율 0.8(정상 상태 조준·정지 = 0.4), 앉기 1, 점프 1.5.
	 */
	FTunerSpreadParams MakeSyntheticParams(float CoolDown)
	{
		FTunerSpreadParams P;
		P.WeaponId = TEXT("Synthetic");
		P.HeatToSpread = MakeLinearCurve({ { 0.0f, 1.0f }, { 10.0f, 11.0f } });
		P.HeatToHeatPerShot = MakeLinearCurve({ { 0.0f, 1.0f } });
		P.HeatToCoolDownPerSecond = MakeLinearCurve({ { 0.0f, CoolDown } });
		P.SpreadRecoveryCooldownDelay = 0.0;
		P.bAllowFirstShotAccuracy = false;
		P.Multiplier_Aiming = 0.5;
		P.Multiplier_StandingStill = 0.8;
		P.Multiplier_Crouching = 1.0;
		P.Multiplier_JumpingOrFalling = 1.5;
		P.FireDelayTimeSecs = 0.2;
		P.RecomputeRanges();
		return P;
	}

	/** 손계산이 쉬운 틱: dt 0.05, 간격 0.2 = 정확히 4틱. */
	FTunerFireScenario MakeSyntheticScenario(int32 ShotCount)
	{
		FTunerFireScenario S;
		S.ShotCount = ShotCount;
		S.FireIntervalSecs = 0.2;
		S.TickDeltaSecs = 0.05;
		return S;
	}
}

// 발사 순서: 트레이스가 AddSpread보다 먼저 → k번째 탄은 k-1번 AddSpread한 heat를 쓴다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimFireOrderTest, "LyraTuner.SpreadSim.FireOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimFireOrderTest::RunTest(const FString& Parameters)
{
	const FTunerSpreadParams P = MakeSyntheticParams(/*CoolDown=*/ 0.0f);
	TestEqual(TEXT("MinHeat"), P.MinHeat, 0.0, 1.0e-6);
	TestEqual(TEXT("MaxHeat"), P.MaxHeat, 10.0, 1.0e-6);
	TestEqual(TEXT("MinSpread"), P.MinSpread, 1.0, 1.0e-6);

	for (const bool bTickBeforeFire : { true, false })
	{
		FTunerFireScenario S = MakeSyntheticScenario(5);
		S.bTickBeforeFire = bTickBeforeFire;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, S);
		if (!TestEqual(TEXT("Shot count"), R.Shots.Num(), 5))
		{
			return false;
		}
		for (int32 i = 0; i < 5; ++i)
		{
			const FTunerShotSample& Shot = R.Shots[i];
			const FString Ctx = FString::Printf(TEXT("TickBeforeFire=%d shot %d"), bTickBeforeFire, i + 1);
			TestEqual(*(Ctx + TEXT(" index")), Shot.ShotIndex, i + 1);
			TestEqual(*(Ctx + TEXT(" heat")), Shot.Heat, static_cast<double>(i), 1.0e-4);
			TestEqual(*(Ctx + TEXT(" base")), Shot.BaseSpreadAngle, static_cast<double>(i + 1), 1.0e-4);
			TestEqual(*(Ctx + TEXT(" multiplier")), Shot.Multiplier, 0.4, 1.0e-4);
			TestEqual(*(Ctx + TEXT(" final")), Shot.FinalSpreadAngle, 0.4 * (i + 1), 1.0e-4);
		}
	}
	return true;
}

// 첫 발 정확도: 허용 && 퍼짐 최소 && 배율 최소(조준 완료·정지·점프 아님)일 때만 0°.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimFirstShotTest, "LyraTuner.SpreadSim.FirstShot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimFirstShotTest::RunTest(const FString& Parameters)
{
	FTunerSpreadParams P = MakeSyntheticParams(/*CoolDown=*/ 0.0f);
	P.bAllowFirstShotAccuracy = true;

	// 조준·정지·Cold: 1발째만 0°, 2발째는 heat 1 → 2° × 0.4.
	{
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, MakeSyntheticScenario(2));
		if (TestEqual(TEXT("Aimed shot count"), R.Shots.Num(), 2))
		{
			TestTrue(TEXT("Aimed shot 1 first-shot"), R.Shots[0].bFirstShotAccuracy);
			TestEqual(TEXT("Aimed shot 1 final"), R.Shots[0].FinalSpreadAngle, 0.0, 1.0e-6);
			TestFalse(TEXT("Aimed shot 2 not first-shot"), R.Shots[1].bFirstShotAccuracy);
			TestEqual(TEXT("Aimed shot 2 final"), R.Shots[1].FinalSpreadAngle, 0.8, 1.0e-4);
		}
	}

	// 간격이 길어 매번 완전히 회복하면 모든 발이 0°. 회복 10/s, 간격 1s.
	{
		FTunerSpreadParams Recovering = MakeSyntheticParams(/*CoolDown=*/ 10.0f);
		Recovering.bAllowFirstShotAccuracy = true;
		FTunerFireScenario S = MakeSyntheticScenario(4);
		S.FireIntervalSecs = 1.0;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(Recovering, S);
		TestEqual(TEXT("Slow fire shot count"), R.Shots.Num(), 4);
		for (const FTunerShotSample& Shot : R.Shots)
		{
			TestTrue(*FString::Printf(TEXT("Slow fire shot %d first-shot"), Shot.ShotIndex), Shot.bFirstShotAccuracy);
		}
	}

	// 1발째부터 첫 발 정확도가 없어야 하는 경우.
	struct FCase
	{
		const TCHAR* Name;
		bool bAiming;
		bool bJumping;
		ETunerSpreadStartHeat StartHeat;
		double ExpectedFinal;
	};
	const FCase Cases[] =
	{
		// 조준 안 함: Lyra는 조준 배율이 목표값에 도달해야 첫 발 정확도. 1° × 1 × 0.8.
		{ TEXT("Not aiming"), false, false, ETunerSpreadStartHeat::Cold, 0.8 },
		// 점프: 점프 배율이 1이 아님. 1° × 0.5 × 0.8 × 1.5.
		{ TEXT("Jumping"), true, true, ETunerSpreadStartHeat::Cold, 0.6 },
		// Equip 시작: heat 5(범위 중간), 회복 0 → 6° × 0.4.
		{ TEXT("Equip start"), true, false, ETunerSpreadStartHeat::Equip, 2.4 },
	};
	for (const FCase& Case : Cases)
	{
		FTunerFireScenario S = MakeSyntheticScenario(1);
		S.bAiming = Case.bAiming;
		S.bJumpingOrFalling = Case.bJumping;
		S.StartHeat = Case.StartHeat;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, S);
		if (TestEqual(*FString::Printf(TEXT("%s shot count"), Case.Name), R.Shots.Num(), 1))
		{
			TestFalse(*FString::Printf(TEXT("%s not first-shot"), Case.Name), R.Shots[0].bFirstShotAccuracy);
			TestEqual(*FString::Printf(TEXT("%s final"), Case.Name), R.Shots[0].FinalSpreadAngle, Case.ExpectedFinal, 1.0e-4);
		}
	}
	return true;
}

// 회복 모드: 실제 Lyra(매 틱 회복) vs 비교용 수정 모드(마지막 발 이후 delay 경과 후).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimRecoveryTest, "LyraTuner.SpreadSim.Recovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimRecoveryTest::RunTest(const FString& Parameters)
{
	// 회복 4/s × dt 0.05 = 틱당 0.2. delay 0.48(틱 경계 0.5와 겹치지 않게).
	FTunerSpreadParams P = MakeSyntheticParams(/*CoolDown=*/ 4.0f);
	P.SpreadRecoveryCooldownDelay = 0.48;
	constexpr double TickTol = 0.051;

	// 회복 모드 비교가 목적이라 틱 순서·간격은 이전 모델로 고정한다(Tick 먼저, 재활성화 틱 없음). 기대값 그대로.
	// LyraActual: 간격 사이 4틱 회복(0.8) → k발째 heat = 0.2(k-1).
	{
		FTunerFireScenario S = MakeSyntheticScenario(5);
		S.bTickBeforeFire = true;
		S.bReactivationFrame = false;
		S.RecoveryMode = ETunerSpreadRecoveryMode::LyraActual;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, S);
		if (TestEqual(TEXT("Actual shot count"), R.Shots.Num(), 5))
		{
			for (int32 i = 0; i < 5; ++i)
			{
				TestEqual(*FString::Printf(TEXT("Actual shot %d heat"), i + 1), R.Shots[i].Heat, 0.2 * i, 1.0e-4);
			}
		}
		// 마지막 발 뒤 heat 0.8 + 1 = 1.8 → 9틱(0.45s)에 최소.
		TestEqual(TEXT("Actual recovery time"), R.RecoveryTimeSecs, 0.45, TickTol);
	}

	// FixedLastFireTime: 간격 0.2 < delay → 연사 중 회복 없음 → k발째 heat = k-1.
	{
		FTunerFireScenario S = MakeSyntheticScenario(5);
		S.bTickBeforeFire = true;
		S.bReactivationFrame = false;
		S.RecoveryMode = ETunerSpreadRecoveryMode::FixedLastFireTime;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, S);
		if (TestEqual(TEXT("Fixed shot count"), R.Shots.Num(), 5))
		{
			for (int32 i = 0; i < 5; ++i)
			{
				TestEqual(*FString::Printf(TEXT("Fixed shot %d heat"), i + 1), R.Shots[i].Heat, static_cast<double>(i), 1.0e-4);
			}
		}
		// 마지막 발 뒤 heat 5. 첫 회복 틱은 경과 0.5s(> 0.48)에서, 이후 25틱 필요 → 0.5 + 24 × 0.05 = 1.7s.
		TestEqual(TEXT("Fixed recovery time"), R.RecoveryTimeSecs, 1.7, TickTol);
	}
	return true;
}

// 틱 양자화: 간격 0.12s, 60fps → 올림 8틱, 재활성화 1틱을 더하면 9틱(0.15s, PIE 실측).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimQuantizationTest, "LyraTuner.SpreadSim.Quantization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimQuantizationTest::RunTest(const FString& Parameters)
{
	const FTunerSpreadParams P = MakeSyntheticParams(/*CoolDown=*/ 0.0f);
	for (const bool bReactivation : { false, true })
	{
		FTunerFireScenario S;
		S.ShotCount = 3;
		S.FireIntervalSecs = 0.12;
		S.TickDeltaSecs = 1.0 / 60.0;
		S.bReactivationFrame = bReactivation;
		const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, S);

		const double Ticks = bReactivation ? 9.0 : 8.0;
		const FString Ctx = FString::Printf(TEXT("Reactivation=%d"), bReactivation);
		TestEqual(*(Ctx + TEXT(" requested interval")), R.FireIntervalSecs, 0.12, 1.0e-6);
		TestEqual(*(Ctx + TEXT(" effective interval")), R.EffectiveFireIntervalSecs, Ticks / 60.0, 1.0e-5);
		if (TestEqual(*(Ctx + TEXT(" shot count")), R.Shots.Num(), 3))
		{
			TestEqual(*(Ctx + TEXT(" shot 2 time")), R.Shots[1].TimeSecs, Ticks / 60.0, 1.0e-5);
			TestEqual(*(Ctx + TEXT(" shot 3 time")), R.Shots[2].TimeSecs, 2.0 * Ticks / 60.0, 1.0e-5);
		}
	}
	TestTrue(TEXT("Default has reactivation frame"), FTunerFireScenario().bReactivationFrame);
	TestFalse(TEXT("Default fires before weapon tick"), FTunerFireScenario().bTickBeforeFire);

	// 재생 모드: 실측 시각(첫 발 기준이 아니어도 첫 발을 0으로 맞춤) 이상인 첫 틱에 쏜다.
	FTunerFireScenario Replay;
	Replay.TickDeltaSecs = 1.0 / 60.0;
	Replay.ShotCount = 99;
	Replay.ShotTimesSecs = { 2.45, 2.60, 2.70 };
	const FTunerSpreadSimResult RR = LyraTuner::Spread::Simulate(P, Replay);
	if (TestEqual(TEXT("Replay shot count from times"), RR.Shots.Num(), 3))
	{
		TestEqual(TEXT("Replay shot 2 time"), RR.Shots[1].TimeSecs, 9.0 / 60.0, 1.0e-5);
		TestEqual(TEXT("Replay shot 3 time"), RR.Shots[2].TimeSecs, 15.0 / 60.0, 1.0e-5);
	}
	return true;
}

// 실제 라이플 값 손계산 비교(12-03 MCP 확인값으로 계산). 조준·정지, FireDelayTimeSecs 0.12 → 실효 9틱(재활성화 포함).
// 12-04 기본값을 PIE 실측에 맞춤: 결과가 PIE(run_20261204_214557) heat·각도와 같다. 이전 기대값(8틱, Tick 먼저)은 1.703°/3.107°.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpreadSimRifleGoldenTest, "LyraTuner.SpreadSim.RifleGolden",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSpreadSimRifleGoldenTest::RunTest(const FString& Parameters)
{
	TValueOrError<FTunerSpreadParams, FString> Read = LyraTuner::Spread::ReadSpreadParams(TEXT("Rifle"));
	if (!TestFalse(TEXT("Rifle read ok"), Read.HasError()))
	{
		AddError(Read.GetError());
		return false;
	}
	const FTunerSpreadParams& P = Read.GetValue();

	// HeatToSpread: 0.085442543→3, 7→8 구간 선형.
	auto RifleSpread = [](double Heat) { return 3.0 + (Heat - 0.085442543) / (7.0 - 0.085442543) * 5.0; };
	constexpr double Multiplier = 0.65 * 0.8;
	// 간격 사이 9틱 × 4/60 = 0.6 회복, heat 4 이하에선 발당 +1 → k발째 heat = 0.4(k-1).
	constexpr double NetPerShot = 1.0 - 9.0 * 4.0 / 60.0;

	const FTunerSpreadSimResult R = LyraTuner::Spread::Simulate(P, FTunerFireScenario());
	TestEqual(TEXT("Effective interval"), R.EffectiveFireIntervalSecs, 9.0 / 60.0, 1.0e-5);
	if (!TestEqual(TEXT("Shot count"), R.Shots.Num(), 10))
	{
		return false;
	}

	TestTrue(TEXT("Shot 1 first-shot"), R.Shots[0].bFirstShotAccuracy);
	TestEqual(TEXT("Shot 1 final"), R.Shots[0].FinalSpreadAngle, 0.0, 1.0e-6);

	// 9발째 heat 3.2 < 4 이므로 1~9발 모두 발당 +1 → 10발째 heat = 9 × NetPerShot = 3.6.
	for (int32 k = 2; k <= 10; ++k)
	{
		const double Heat = NetPerShot * (k - 1);
		const FTunerShotSample& Shot = R.Shots[k - 1];
		TestEqual(*FString::Printf(TEXT("Shot %d heat"), k), Shot.Heat, Heat, 2.0e-3);
		TestEqual(*FString::Printf(TEXT("Shot %d final"), k), Shot.FinalSpreadAngle, RifleSpread(Heat) * Multiplier, 1.0e-3);
	}
	// 기준 값 직접 기록(PIE 실측과 같음): 2발째 1.678279°, 10발째 2.881538°.
	TestEqual(TEXT("Shot 2 final literal"), R.Shots[1].FinalSpreadAngle, 1.678279, 2.0e-3);
	TestEqual(TEXT("Shot 10 final literal"), R.Shots[9].FinalSpreadAngle, 2.881538, 2.0e-3);

	// Equip 시작: 발사가 Tick보다 먼저라 첫 발은 장착 heat 6 그대로, 첫 발 정확도 없음.
	{
		FTunerFireScenario S;
		S.ShotCount = 1;
		S.StartHeat = ETunerSpreadStartHeat::Equip;
		const FTunerSpreadSimResult E = LyraTuner::Spread::Simulate(P, S);
		if (TestEqual(TEXT("Equip shot count"), E.Shots.Num(), 1))
		{
			TestEqual(TEXT("Equip shot 1 heat"), E.Shots[0].Heat, 6.0, 1.0e-4);
			TestFalse(TEXT("Equip shot 1 not first-shot"), E.Shots[0].bFirstShotAccuracy);
		}
	}
	return true;
}

#endif

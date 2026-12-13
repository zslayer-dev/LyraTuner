#include "Misc/AutomationTest.h"
#include "PIE/TunerPIEBurstCompare.h"
#include "TunerBurstGate.h"
#include "TunerChangeOps.h"
#include "TunerPIEDriver.h"
#include "TunerRecoilSim.h"
#include "TunerRecoilSimInternal.h"
#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.7 S5 점사 테스트. 기대값은 손계산(틱 1/60s, 라이플 기본 간격 9틱 = 0.15s).
 * 게이트·일정·탐색·PIE 비교는 순수 함수로, 레지스트리·실패 경로는 CP_Rifle(읽기만, 점사 0)을 쓴다.
 * "차단 잔류"는 Block/Unblock 액션을 횟수로 세는 가짜 ASC(엔진 BlockedAbilityTags도 횟수, AbilitySystemComponent_Abilities.cpp:1456)로 확인한다.
 */
namespace LyraTunerBurstTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr double Dt = 1.0 / 60.0;
	constexpr int32 RifleTicks = 9;

	FTunerBurstParams Burst(int32 Count, float Cooldown)
	{
		FTunerBurstParams P;
		P.BurstCount = Count;
		P.BurstCooldown = Cooldown;
		return P;
	}

	/** Block/Unblock 횟수를 세는 가짜 ASC. 0이면 잔류 없음. */
	struct FBlockCounter
	{
		int32 Count = 0;
		int32 Blocks = 0;
		void Apply(ETunerBurstAction Action)
		{
			if (Action == ETunerBurstAction::Block) { ++Count; ++Blocks; }
			if (Action == ETunerBurstAction::Unblock) { --Count; }
		}
	};

	FTunerRecoilTargetSpec CycleSpec(int32 ShotCount, ETunerCompare Compare, double Target)
	{
		FTunerRecoilTargetSpec S;
		S.Metric = ETunerRecoilMetric::BurstCycleTime;
		S.ShotCount = ShotCount;
		S.Compare = Compare;
		S.Target = Target;
		return S;
	}

	LyraTuner::RecoilInternal::FCombatSimParams Combat(int32 Count, float Cooldown)
	{
		LyraTuner::RecoilInternal::FCombatSimParams P;
		P.Recoil.VerticalKickDeg = 0.45f;
		P.Recoil.FirstShotScale = 1.3f;
		P.Recoil.RecoveryDelay = 0.15f;
		P.Recoil.RecoveryRateDegPerSec = 10.0f;
		P.Recoil.PatternSeed = 7;
		P.Burst = Burst(Count, Cooldown);
		return P;
	}

	/** 점사 기록 한 줄. */
	FTunerBurstEvent Ev(ETunerBurstEventType Type, int32 Tick, int32 ShotInBurst = 0, const TCHAR* Reason = TEXT(""), bool bResidue = false)
	{
		FTunerBurstEvent E;
		E.Type = Type;
		E.Time = 100.0 + Tick * Dt;
		E.ShotInBurst = ShotInBurst;
		E.Reason = Reason;
		E.bResidue = bResidue;
		return E;
	}

	/** 3점사·쿨다운 0.3s 점사 하나: 발 Start, +9, +18, Block, 해제 +36(시뮬 일정과 같음). */
	void AddFullBurst(TArray<FTunerBurstEvent>& Events, int32 Start, int32 IntervalTicks = RifleTicks)
	{
		Events.Add(Ev(ETunerBurstEventType::Shot, Start, 1));
		Events.Add(Ev(ETunerBurstEventType::Shot, Start + IntervalTicks, 2));
		Events.Add(Ev(ETunerBurstEventType::Shot, Start + 2 * IntervalTicks, 3));
		Events.Add(Ev(ETunerBurstEventType::Block, Start + 2 * IntervalTicks, 3));
		Events.Add(Ev(ETunerBurstEventType::Unblock, Start + 2 * IntervalTicks + 18, 0));
	}
}

// 게이트 1: N발까지 재활성화, N발째 Block, 이미 막혔으면 다시 Block 안 함
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstGateBlockTest, "LyraTuner.Combat.Burst.GateBlockAndReactivate", LyraTunerBurstTest::Flags)
bool FTunerBurstGateBlockTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	const FTunerBurstParams P = Burst(3, 0.3f);
	FTunerBurstGate Gate;
	FBlockCounter Asc;

	Asc.Apply(Gate.OnCommit(P, 1.0));
	TestTrue(TEXT("Shot 1 firing"), Gate.Phase == ETunerBurstPhase::Firing);
	TestTrue(TEXT("End 1 -> reactivate"), Gate.OnAbilityEnded(P) == ETunerBurstAction::Reactivate);
	Asc.Apply(Gate.OnCommit(P, 1.15));
	TestTrue(TEXT("End 2 -> reactivate"), Gate.OnAbilityEnded(P) == ETunerBurstAction::Reactivate);
	const ETunerBurstAction Third = Gate.OnCommit(P, 1.3);
	Asc.Apply(Third);
	TestTrue(TEXT("Shot 3 -> block"), Third == ETunerBurstAction::Block);
	TestTrue(TEXT("Cooldown phase"), Gate.Phase == ETunerBurstPhase::Cooldown);
	TestTrue(TEXT("End 3 -> no reactivate"), Gate.OnAbilityEnded(P) == ETunerBurstAction::None);
	TestEqual(TEXT("Blocked once"), Asc.Count, 1);

	// 차단 중에 커밋이 새어 들어와도(다른 경로) 다시 Block하지 않는다(횟수 누적 방지)
	for (int32 i = 0; i < 3; ++i)
	{
		Asc.Apply(Gate.OnCommit(P, 1.4 + i * 0.15));
	}
	TestEqual(TEXT("Still one block"), Asc.Blocks, 1);
	Asc.Apply(Gate.Reset());
	TestEqual(TEXT("No residue after reset"), Asc.Count, 0);
	return true;
}

// 게이트 2: 쿨다운은 마지막 발부터, 입력을 뗀 틱을 본 뒤에 해제
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstGateCooldownTest, "LyraTuner.Combat.Burst.GateCooldownRelease", LyraTunerBurstTest::Flags)
bool FTunerBurstGateCooldownTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	const FTunerBurstParams P = Burst(3, 0.3f);
	FTunerBurstGate Gate;
	FBlockCounter Asc;
	Asc.Apply(Gate.OnCommit(P, 1.0));
	Asc.Apply(Gate.OnCommit(P, 1.15));
	Asc.Apply(Gate.OnCommit(P, 1.3));

	TestTrue(TEXT("Before cooldown"), Gate.OnTick(P, 1.5, false) == ETunerBurstAction::None);
	TestTrue(TEXT("Just before 1.6"), Gate.OnTick(P, 1.59, false) == ETunerBurstAction::None);
	const ETunerBurstAction At = Gate.OnTick(P, 1.6, false);
	Asc.Apply(At);
	TestTrue(TEXT("Unblock at last shot + cooldown"), At == ETunerBurstAction::Unblock);
	TestTrue(TEXT("Idle"), Gate.Phase == ETunerBurstPhase::Idle);
	TestEqual(TEXT("No residue"), Asc.Count, 0);
	TestTrue(TEXT("Second tick no double unblock"), Gate.OnTick(P, 1.7, false) == ETunerBurstAction::None);
	return true;
}

// 게이트 3(실패 경로): 쿨다운이 지나도 누르고 있으면 차단 유지, 떼면 해제
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstGateHeldTest, "LyraTuner.Combat.Burst.GateHeldStaysBlocked", LyraTunerBurstTest::Flags)
bool FTunerBurstGateHeldTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	const FTunerBurstParams P = Burst(3, 0.3f);
	FTunerBurstGate Gate;
	Gate.OnCommit(P, 1.0);
	Gate.OnCommit(P, 1.15);
	Gate.OnCommit(P, 1.3);
	for (double T = 1.4; T < 3.0; T += 0.1)
	{
		TestTrue(*FString::Printf(TEXT("Held at %.1f stays blocked"), T), Gate.OnTick(P, T, true) == ETunerBurstAction::None);
	}
	TestTrue(TEXT("Still blocked"), Gate.bBlocked && Gate.Phase == ETunerBurstPhase::Cooldown);
	TestTrue(TEXT("Release -> unblock"), Gate.OnTick(P, 3.0, false) == ETunerBurstAction::Unblock);
	return true;
}

// 게이트 4: BurstCount 0이면 아무것도 안 함, 일정은 기본 간격, 점사 지표 없음
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstDisabledTest, "LyraTuner.Combat.Burst.DisabledWhenZero", LyraTunerBurstTest::Flags)
bool FTunerBurstDisabledTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	using namespace LyraTuner::RecoilInternal;
	const FTunerBurstParams P = Burst(0, 0.3f);
	FTunerBurstGate Gate;
	for (int32 i = 0; i < 5; ++i)
	{
		TestTrue(TEXT("Commit no action"), Gate.OnCommit(P, 1.0 + i * 0.15) == ETunerBurstAction::None);
		TestTrue(TEXT("End no reactivate"), Gate.OnAbilityEnded(P) == ETunerBurstAction::None);
		TestTrue(TEXT("Tick no action"), Gate.OnTick(P, 1.05 + i * 0.15, false) == ETunerBurstAction::None);
	}
	TestFalse(TEXT("Not active"), Gate.IsActive() || Gate.bBlocked);

	const FTunerBurstSchedule S = TunerMakeBurstSchedule(P, 4, RifleTicks, Dt);
	TestEqual(TEXT("4 shots"), S.ShotTimesSecs.Num(), 4);
	TestEqual(TEXT("Uniform last"), S.ShotTimesSecs.Last(), 27 * Dt, 1e-9);
	TestEqual(TEXT("No cycle"), S.FirstCycleSecs, -1.0, 1e-9);

	const FTunerRecoilSimResult Sim = SimulateCombat(Combat(0, 0.3f), MakeShotTimes(10, RifleTicks, Dt), 10, Dt);
	const FTunerMetricEval Eval = LyraTuner::Recoil::EvaluateMetric(Sim, CycleSpec(10, ETunerCompare::LessEqual, 1.0));
	TestFalse(TEXT("Burst metric invalid when off"), Eval.bValid || Eval.bPass);
	TestEqual(TEXT("Recoil unchanged (10 shots)"), Sim.Shots.Num(), 10);
	return true;
}

// 실패 경로: 교체(점사 중)·탄 부족(재활성화 실패)·사망(쿨다운 중)·점사 끔 -> 초기화, 차단 잔류 0, 다음 점사 정상
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstResetTest, "LyraTuner.Combat.Burst.ResetNoResidue", LyraTunerBurstTest::Flags)
bool FTunerBurstResetTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	const FTunerBurstParams P = Burst(3, 0.3f);

	// 교체: 2발 쏜 뒤(차단 전) -> Unblock 없음, Idle
	{
		FTunerBurstGate Gate;
		FBlockCounter Asc;
		Asc.Apply(Gate.OnCommit(P, 1.0));
		Asc.Apply(Gate.OnCommit(P, 1.15));
		TestTrue(TEXT("Swap before block: no unblock"), Gate.Reset() == ETunerBurstAction::None);
		TestTrue(TEXT("Swap: idle, residue 0"), !Gate.IsActive() && Asc.Count == 0);
	}
	// 탄 부족: 재활성화 실패 -> 초기화, 그 뒤 첫 커밋은 새 점사 1발째
	{
		FTunerBurstGate Gate;
		FBlockCounter Asc;
		Asc.Apply(Gate.OnCommit(P, 1.0));
		TestTrue(TEXT("Wants reactivate"), Gate.OnAbilityEnded(P) == ETunerBurstAction::Reactivate);
		Asc.Apply(Gate.Reset());
		Asc.Apply(Gate.OnCommit(P, 3.0));
		TestEqual(TEXT("Ammo: next commit starts new burst"), Gate.ShotsInBurst, 1);
		TestEqual(TEXT("Ammo: residue 0"), Asc.Count, 0);
	}
	// 사망: 쿨다운 중(차단 상태) -> Unblock 한 번, 두 번째 초기화는 아무것도 안 함
	{
		FTunerBurstGate Gate;
		FBlockCounter Asc;
		Asc.Apply(Gate.OnCommit(P, 1.0));
		Asc.Apply(Gate.OnCommit(P, 1.15));
		Asc.Apply(Gate.OnCommit(P, 1.3));
		TestEqual(TEXT("Blocked"), Asc.Count, 1);
		const ETunerBurstAction First = Gate.Reset();
		Asc.Apply(First);
		TestTrue(TEXT("Death: unblock"), First == ETunerBurstAction::Unblock);
		Asc.Apply(Gate.Reset());
		TestEqual(TEXT("Death: residue 0 after double reset"), Asc.Count, 0);
	}
	// 점사 끔(승인으로 BurstCount 0) 중 차단 -> 다음 커밋에서 Unblock
	{
		FTunerBurstGate Gate;
		FBlockCounter Asc;
		Asc.Apply(Gate.OnCommit(P, 1.0));
		Asc.Apply(Gate.OnCommit(P, 1.15));
		Asc.Apply(Gate.OnCommit(P, 1.3));
		Asc.Apply(Gate.OnCommit(Burst(0, 0.3f), 2.0));
		TestTrue(TEXT("Disabled: residue 0, idle"), Asc.Count == 0 && !Gate.IsActive());
	}
	return true;
}

// 일정 손계산: 3점사·쿨다운 0.3s·9틱 -> 발 0,9,18 | 해제 36(=18+18) | 다음 점사 37,46,55 | 해제 73 | 74
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstScheduleTest, "LyraTuner.Combat.Burst.ScheduleHandCalc", LyraTunerBurstTest::Flags)
bool FTunerBurstScheduleTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	using namespace LyraTuner::RecoilInternal;
	const FTunerBurstSchedule S = TunerMakeBurstSchedule(Burst(3, 0.3f), 7, RifleTicks, Dt);
	const int32 Ticks[] = { 0, 9, 18, 37, 46, 55, 74 };
	if (TestEqual(TEXT("7 shots"), S.ShotTimesSecs.Num(), 7))
	{
		for (int32 i = 0; i < 7; ++i)
		{
			TestEqual(*FString::Printf(TEXT("Shot %d tick %d"), i + 1, Ticks[i]), S.ShotTimesSecs[i], Ticks[i] * Dt, 1e-9);
		}
	}
	TestTrue(TEXT("Unblocks 36, 73"), S.UnblockTimesSecs.Num() >= 2 && FMath::IsNearlyEqual(S.UnblockTimesSecs[0], 36 * Dt, 1e-9)
		&& FMath::IsNearlyEqual(S.UnblockTimesSecs[1], 73 * Dt, 1e-9));
	TestEqual(TEXT("Cycle = 2x0.15 + 0.3"), S.FirstCycleSecs, 0.6, 1e-9);

	// 쿨다운이 발사 간격보다 짧으면 앞 발 어빌리티가 끝나야 하므로 기본 간격 그대로(해제 24 -> 다음 27)
	const FTunerBurstSchedule Short = TunerMakeBurstSchedule(Burst(3, 0.1f), 4, RifleTicks, Dt);
	TestEqual(TEXT("Short cooldown: 4th shot at 27"), Short.ShotTimesSecs.Last(), 27 * Dt, 1e-9);

	// 시뮬 지표: 점사 안 간격 = 기본 9틱 - 1 = 8틱(PIE 실측) -> 1회 시간 = 2×8/60 + 0.3 = 34/60. 반동은 점사 사이 회복을 반영
	const FTunerRecoilSimResult Sim = SimulateCombat(Combat(3, 0.3f), MakeShotTimes(7, RifleTicks, Dt), 7, Dt);
	const FTunerMetricEval Eval = LyraTuner::Recoil::EvaluateMetric(Sim, CycleSpec(7, ETunerCompare::LessEqual, 0.6));
	TestTrue(TEXT("Metric 34/60 pass"), Eval.bValid && Eval.bPass && FMath::IsNearlyEqual(Eval.Value, 34.0 / 60.0, 1e-9));
	TestEqual(TEXT("Burst interval 8 ticks"), Sim.BurstShotIntervalSecs, 8.0 / 60.0, 1e-9);
	TestTrue(TEXT("Recovered between bursts"), Sim.Shots.Num() == 7 && Sim.Shots[3].PreAccumPitch < Sim.Shots[2].AccumPitch);
	// 첫 점사를 끝까지 못 쏘면(ShotCount < BurstCount) 지표 없음
	const FTunerRecoilSimResult Partial = SimulateCombat(Combat(3, 0.3f), MakeShotTimes(2, RifleTicks, Dt), 2, Dt);
	TestFalse(TEXT("Partial burst: no metric"), LyraTuner::Recoil::EvaluateMetric(Partial, CycleSpec(2, ETunerCompare::LessEqual, 1.0)).bValid);
	return true;
}

// 탐색: BurstCount는 정수만, 쿨다운은 격자·이분. 1회 시간 = (N-1)×8/60 + 쿨다운(점사 안 간격 8틱)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstSearchTest, "LyraTuner.Combat.Burst.SearchInteger", LyraTunerBurstTest::Flags)
bool FTunerBurstSearchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	using namespace LyraTuner::RecoilInternal;
	const TArray<double> Base = MakeShotTimes(5, RifleTicks, Dt);

	// 1회 시간 ≥ 0.69 -> N = 3(34/60) 불통과, 4(42/60 = 0.7)·5(50/60) 통과(틱 곱 오차를 피해 0.69), 현재 1에 가까운 4
	TValueOrError<FTunerRecoilSearchResult, FString> Count = SearchCombatParam(Combat(1, 0.3f), Base, Dt, TEXT("BurstCount"), 0.0, 5.0,
		CycleSpec(5, ETunerCompare::GreaterEqual, 0.69));
	if (TestFalse(TEXT("Count search ok"), Count.HasError()))
	{
		const FTunerRecoilSearchResult& R = Count.GetValue();
		TestTrue(TEXT("Found 4 (integer)"), R.bFound && R.CandidateValue == 4.0);
		TestEqual(TEXT("After 0.7"), R.After.Value, 0.7, 1e-9);
		TestEqual(TEXT("Evaluations = current + 6 integers"), R.Evaluations, 7);
	}

	// 3점사 1회 시간 ≤ 0.5 -> 쿨다운 ≤ 0.5 - 16/60 = 0.2333
	TValueOrError<FTunerRecoilSearchResult, FString> Cool = SearchCombatParam(Combat(3, 0.3f), Base, Dt, TEXT("BurstCooldown"), 0.1, 1.0,
		CycleSpec(3, ETunerCompare::LessEqual, 0.5 + 1e-6));
	if (TestFalse(TEXT("Cooldown search ok"), Cool.HasError()))
	{
		const FTunerRecoilSearchResult& R = Cool.GetValue();
		TestTrue(TEXT("Cooldown found <= 0.2334"), R.bFound && R.CandidateValue <= 0.2334 && R.CandidateValue >= 0.21);
		TestTrue(TEXT("After passes"), R.After.bPass && R.After.Value <= 0.5 + 1e-6);
	}
	return true;
}

// 실패 경로: 해 없음(쿨다운 하한에서도 1회 시간 16/60 + 0.1 = 0.367 > 0.3), 실제 라이플은 점사 0이라 지표 없음 -> 해 없음·변경안 없음
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstUnreachableTest, "LyraTuner.Combat.Burst.Unreachable", LyraTunerBurstTest::Flags)
bool FTunerBurstUnreachableTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	using namespace LyraTuner::RecoilInternal;
	TValueOrError<FTunerRecoilSearchResult, FString> R = SearchCombatParam(Combat(3, 0.3f), MakeShotTimes(3, RifleTicks, Dt), Dt,
		TEXT("BurstCooldown"), 0.1, 1.0, CycleSpec(3, ETunerCompare::LessEqual, 0.3));
	if (TestFalse(TEXT("Search ok"), R.HasError()))
	{
		TestFalse(TEXT("Not found"), R.GetValue().bFound);
		TestEqual(TEXT("Closest = 0.1"), R.GetValue().CandidateValue, 0.1, 1e-6);
	}

	TValueOrError<FTunerRecoilSuggestion, FString> Suggestion = LyraTuner::Recoil::SuggestForTarget(TEXT("Rifle.BurstCooldown"),
		CycleSpec(3, ETunerCompare::LessEqual, 0.5), TEXT("Burst off test"));
	if (TestFalse(TEXT("Suggest ok"), Suggestion.HasError()))
	{
		TestFalse(TEXT("Burst off: no solution"), Suggestion.GetValue().Search.bFound || Suggestion.GetValue().bProposed);
		TestFalse(TEXT("Burst off: metric invalid"), Suggestion.GetValue().Search.Before.bValid);
	}
	else
	{
		AddError(Suggestion.GetError());
	}
	return true;
}

// 레지스트리 고정 범위 + 경계값 거부 + 점사 꺼진 무기 PIE 점사 실행 거부
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstRegistryTest, "LyraTuner.Combat.Burst.RegistryAndBounds", LyraTunerBurstTest::Flags)
bool FTunerBurstRegistryTest::RunTest(const FString& Parameters)
{
	for (const TCHAR* Weapon : { TEXT("Rifle"), TEXT("Pistol") })
	{
		const FString CountId = FString::Printf(TEXT("%s.BurstCount"), Weapon);
		const FString CoolId = FString::Printf(TEXT("%s.BurstCooldown"), Weapon);
		const FTunerStatDesc* CountDesc = FTunerStatRegistry::Find(*CountId);
		const FTunerStatDesc* CoolDesc = FTunerStatRegistry::Find(*CoolId);
		if (!TestNotNull(*CountId, CountDesc) || !TestNotNull(*CoolId, CoolDesc))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s range 0~5"), *CountId), CountDesc->Min == 0.0 && CountDesc->Max == 5.0
			&& CountDesc->AccessorType == LyraTuner::Recoil::GetAccessorType());
		TestTrue(*FString::Printf(TEXT("%s range 0.1~1.0"), *CoolId), FMath::IsNearlyEqual(CoolDesc->Min, 0.1) && FMath::IsNearlyEqual(CoolDesc->Max, 1.0));
		TValueOrError<double, FString> Value = LyraTuner::ReadStat(*CountId);
		TestTrue(*FString::Printf(TEXT("%s = 0 (off)"), *CountId), Value.HasValue() && Value.GetValue() == 0.0);
	}

	TestTrue(TEXT("BurstCount -1 rejected"), LyraTuner::ProposeChange(TEXT("Rifle.BurstCount"), -1.0, TEXT("bound test")).HasError());
	TestTrue(TEXT("BurstCount 6 rejected"), LyraTuner::ProposeChange(TEXT("Rifle.BurstCount"), 6.0, TEXT("bound test")).HasError());
	TestTrue(TEXT("BurstCooldown 0.05 rejected"), LyraTuner::ProposeChange(TEXT("Rifle.BurstCooldown"), 0.05, TEXT("bound test")).HasError());
	TestTrue(TEXT("BurstCooldown 1.5 rejected"), LyraTuner::ProposeChange(TEXT("Rifle.BurstCooldown"), 1.5, TEXT("bound test")).HasError());
	// 정수 스탯에 소수: 승인 뒤 접근기 쓰기에서 실패하기 전에 변경안 단계에서 거부(cl-review CL141 R1)
	const TValueOrError<FTunerChangeProposal, FString> Fraction = LyraTuner::ProposeChange(TEXT("Rifle.BurstCount"), 2.5, TEXT("bound test"));
	TestTrue(TEXT("BurstCount 2.5 rejected as non-integer"), Fraction.HasError() && Fraction.GetError().Contains(TEXT("not an integer")));
	const FTunerStatDesc* CountDesc = FTunerStatRegistry::Find(TEXT("Rifle.BurstCount"));
	const FTunerStatDesc* CoolDesc = FTunerStatRegistry::Find(TEXT("Rifle.BurstCooldown"));
	TestTrue(TEXT("Integer flag only on BurstCount"), CountDesc && CountDesc->bInteger && CoolDesc && !CoolDesc->bInteger);

	TestTrue(TEXT("PIE burst run rejected while burst off"), LyraTuner::PIE::MakeBurstRunSpec(TEXT("Rifle"), 9, 0).HasError());
	TestTrue(TEXT("SwapAfterShot >= ShotCount rejected"), LyraTuner::PIE::MakeBurstRunSpec(TEXT("Rifle"), 9, 9).HasError());
	return true;
}

// PIE 비교 1: 점사 2개 일치 + 탄 부족 초기화(잔류 0, 뒤에 사격) -> PASS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstPIEMatchTest, "LyraTuner.PIE.Burst.MatchesSim", LyraTunerBurstTest::Flags)
bool FTunerBurstPIEMatchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	TArray<FTunerBurstEvent> Events;
	AddFullBurst(Events, 0);
	AddFullBurst(Events, 37);
	// 3번째 점사는 2발 뒤 탄 부족(재활성화 실패) -> 초기화, 재장전 뒤 새 점사
	Events.Add(Ev(ETunerBurstEventType::Shot, 74, 1));
	Events.Add(Ev(ETunerBurstEventType::Shot, 83, 2));
	Events.Add(Ev(ETunerBurstEventType::Reset, 92, 0, TEXT("activate-failed")));
	Events.Add(Ev(ETunerBurstEventType::Shot, 250, 1));

	const FTunerPIEBurstReport R = LyraTuner::PIE::CompareBurst(Events, Burst(3, 0.3f), RifleTicks * Dt, 0.6, Dt);
	TestEqual(TEXT("4 bursts seen"), R.Bursts.Num(), 4);
	TestEqual(TEXT("2 full bursts compared"), R.FullBurstCount, 2);
	TestTrue(TEXT("Timing pass"), R.bTimingPass);
	TestTrue(TEXT("Reset: residue 0, shot after"), R.bResetPass && R.Resets.Num() == 1 && R.Resets[0].bShotAfter && R.ResidueCount == 0);
	TestTrue(TEXT("Pass"), R.bPass && R.Markdown.Contains(TEXT("PASS")));

	// 해제가 1프레임 늦어도(탭 위상) 통과
	TArray<FTunerBurstEvent> Late;
	AddFullBurst(Late, 0);
	Late.Last().Time += Dt;
	TestTrue(TEXT("+1 frame unblock passes"), LyraTuner::PIE::CompareBurst(Late, Burst(3, 0.3f), RifleTicks * Dt, 0.6, Dt).bTimingPass);
	return true;
}

// PIE 비교 2: 간격 2프레임 어긋남·차단 잔류·초기화 뒤 사격 없음·점사 기록 없음 -> 각각 불통과
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerBurstPIEMismatchTest, "LyraTuner.PIE.Burst.DetectsMismatch", LyraTunerBurstTest::Flags)
bool FTunerBurstPIEMismatchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerBurstTest;
	const FTunerBurstParams P = Burst(3, 0.3f);

	TArray<FTunerBurstEvent> Slow;
	AddFullBurst(Slow, 0, RifleTicks + 2);
	TestFalse(TEXT("Interval +2 frames fails"), LyraTuner::PIE::CompareBurst(Slow, P, RifleTicks * Dt, 0.6, Dt).bTimingPass);

	TArray<FTunerBurstEvent> Residue;
	AddFullBurst(Residue, 0);
	Residue.Add(Ev(ETunerBurstEventType::Shot, 37, 1));
	Residue.Add(Ev(ETunerBurstEventType::Reset, 40, 0, TEXT("swap"), /*bResidue*/ true));
	Residue.Add(Ev(ETunerBurstEventType::Shot, 60, 0));
	const FTunerPIEBurstReport ResidueReport = LyraTuner::PIE::CompareBurst(Residue, P, RifleTicks * Dt, 0.6, Dt);
	TestTrue(TEXT("Residue counted, fails"), ResidueReport.ResidueCount == 1 && !ResidueReport.bResetPass && !ResidueReport.bPass);

	TArray<FTunerBurstEvent> NoShotAfter;
	AddFullBurst(NoShotAfter, 0);
	NoShotAfter.Add(Ev(ETunerBurstEventType::Shot, 37, 1));
	NoShotAfter.Add(Ev(ETunerBurstEventType::Reset, 40, 0, TEXT("swap")));
	TestFalse(TEXT("No shot after reset fails"), LyraTuner::PIE::CompareBurst(NoShotAfter, P, RifleTicks * Dt, 0.6, Dt).bResetPass);

	TestFalse(TEXT("No burst events fails"), LyraTuner::PIE::CompareBurst({}, P, RifleTicks * Dt, 0.6, Dt).bPass);

	// 교체 실행(끝까지 쏜 점사 없음): 시간은 해당 없음으로 통과, 초기화 판정만 본다
	TArray<FTunerBurstEvent> Swap;
	Swap.Add(Ev(ETunerBurstEventType::Shot, 0, 1));
	Swap.Add(Ev(ETunerBurstEventType::Shot, 8, 2));
	Swap.Add(Ev(ETunerBurstEventType::Reset, 10, 0, TEXT("swap")));
	Swap.Add(Ev(ETunerBurstEventType::Shot, 30, 0));
	TestFalse(TEXT("Swap run fails when full burst required"), LyraTuner::PIE::CompareBurst(Swap, P, RifleTicks * Dt, 0.6, Dt).bPass);
	TestTrue(TEXT("Swap run passes without full burst"), LyraTuner::PIE::CompareBurst(Swap, P, RifleTicks * Dt, 0.6, Dt, false).bPass);
	return true;
}

#endif

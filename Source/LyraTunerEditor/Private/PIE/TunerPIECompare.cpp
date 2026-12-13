#include "TunerPIECompare.h"

#include "TunerSpreadSim.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerPIECompare)

namespace LyraTuner::PIE
{
namespace CompareDetail
{
	constexpr double HeatTolerance = 1.0e-3;
	constexpr double AngleTolerance = 0.01;

	/** 무기 인스턴스 클래스 이름(B_WeaponInstance_Rifle_C)에서 시뮬레이터 무기 Id를 찾는다. */
	FName FindWeaponId(const FString& WeaponClass)
	{
		for (const FName Id : Spread::GetSupportedWeapons())
		{
			if (WeaponClass.Contains(FString::Printf(TEXT("_%s_"), *Id.ToString())))
			{
				return Id;
			}
		}
		return NAME_None;
	}

	const TCHAR* Mark(bool bOk)
	{
		return bOk ? TEXT("일치") : TEXT("불일치");
	}

	/** 지표에 세는 사격(사격 시작 이후 사격 어빌리티)만. */
	TArray<const FTunerPIEShot*> GetFireShots(const FTunerPIESpreadLog& Log)
	{
		TArray<const FTunerPIEShot*> FireShots;
		for (const FTunerPIEShot& Shot : Log.Shots)
		{
			if (IsCountedFire(Log, Shot))
			{
				FireShots.Add(&Shot);
			}
		}
		return FireShots;
	}

	/** 기록의 평균 dt. 프레임 기록이 없으면(테스트 등) 60fps로 본다. */
	double GetDt(const FTunerPIESpreadLog& Log)
	{
		const FTunerPIESpreadSummary Summary = Summarize(Log);
		return Summary.FrameDeltaMean > 0.0 ? Summary.FrameDeltaMean : 1.0 / 60.0;
	}

	/** 실측 사격 시각(첫 발 기준)을 그대로 재생하는 사격 조건. */
	FTunerFireScenario MakeReplayScenario(const TArray<const FTunerPIEShot*>& FireShots, double Dt, bool bAiming)
	{
		FTunerFireScenario Scenario;
		Scenario.TickDeltaSecs = Dt;
		Scenario.bAiming = bAiming;
		Scenario.bStandingStill = true;
		Scenario.StartHeat = ETunerSpreadStartHeat::Cold;
		Scenario.StartWorldTimeSecs = FireShots[0]->State.WorldTime;
		Scenario.PostFireSimSecs = 5.0;
		for (const FTunerPIEShot* Shot : FireShots)
		{
			Scenario.ShotTimesSecs.Add(Shot->State.WorldTime - FireShots[0]->State.WorldTime);
		}
		return Scenario;
	}

	/** 에셋 값 사본을 읽고 PIE에서 덮어쓴 값을 똑같이 넣는다. */
	TValueOrError<FTunerSpreadParams, FString> ReadParamsWithOverrides(FName WeaponId, const TMap<FString, double>& Overrides)
	{
		TValueOrError<FTunerSpreadParams, FString> Params = Spread::ReadSpreadParams(WeaponId);
		if (Params.HasError())
		{
			return Params;
		}
		FTunerSpreadParams P = Params.StealValue();
		for (const TPair<FString, double>& Pair : Overrides)
		{
			TValueOrError<void, FString> Set = Spread::SetParam(P, Pair.Key, Pair.Value);
			if (Set.HasError())
			{
				return MakeError(Set.StealError());
			}
		}
		return MakeValue(MoveTemp(P));
	}

	/** 마지막 사격 프레임 이후의 프레임 기록(순서대로). */
	TArray<const FTunerPIEFrame*> GetFramesAfter(const FTunerPIESpreadLog& Log, int64 Frame)
	{
		TArray<const FTunerPIEFrame*> Out;
		for (const FTunerPIEFrame& F : Log.Frames)
		{
			if (F.Frame > Frame)
			{
				Out.Add(&F);
			}
		}
		return Out;
	}
}

TValueOrError<FTunerPIECompareReport, FString> CompareWithSim(const FTunerPIESpreadLog& Log, bool bAiming, bool bTapFire, const TMap<FString, double>& ParamOverrides)
{
	using namespace CompareDetail;

	const TArray<const FTunerPIEShot*> FireShots = GetFireShots(Log);
	if (FireShots.Num() < 2)
	{
		return MakeError(FString::Printf(TEXT("사격이 %d발이라 비교하지 않음(2발 이상 필요)"), FireShots.Num()));
	}

	FTunerPIECompareReport R;
	R.WeaponId = FindWeaponId(Log.WeaponClass);
	if (R.WeaponId.IsNone())
	{
		return MakeError(FString::Printf(TEXT("시뮬레이터가 지원하지 않는 무기: %s"), *Log.WeaponClass));
	}
	TValueOrError<FTunerSpreadParams, FString> Params = ReadParamsWithOverrides(R.WeaponId, ParamOverrides);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}

	const FTunerPIESpreadSummary Summary = Summarize(Log);
	double DtMin = TNumericLimits<double>::Max();
	double DtMax = 0.0;
	for (const FTunerPIEFrame& F : Log.Frames)
	{
		DtMin = FMath::Min(DtMin, F.DeltaSecs);
		DtMax = FMath::Max(DtMax, F.DeltaSecs);
	}
	const bool bFixedDt = Log.Frames.Num() > 0 && DtMax - DtMin < 1.0e-5;
	const double Dt = GetDt(Log);

	// 실측 시각 재생(첫 발 기준).
	const FTunerFireScenario Scenario = MakeReplayScenario(FireShots, Dt, bAiming);

	const FTunerSpreadSimResult Sim = Spread::Simulate(Params.GetValue(), Scenario);
	if (Sim.Shots.Num() != FireShots.Num())
	{
		return MakeError(FString::Printf(TEXT("시뮬 발 수 %d가 실측 %d와 다름"), Sim.Shots.Num(), FireShots.Num()));
	}

	// 틱 순서 판정: 첫 발 프레임 끝 heat. 회복 조건(월드 시간 > delay)은 실측 시점에서 항상 참(LastFireTime 버그).
	{
		const FTunerSpreadParams& P = Params.GetValue();
		const float MinHeat = static_cast<float>(P.MinHeat);
		const float MaxHeat = static_cast<float>(P.MaxHeat);
		const float FDt = static_cast<float>(Dt);
		const float H0 = static_cast<float>(FireShots[0]->State.Heat);
		const float AfterShot = FMath::Clamp(H0 + P.HeatToHeatPerShot.Eval(H0), MinHeat, MaxHeat);
		R.FireFirstFrameHeat = FMath::Clamp(AfterShot - P.HeatToCoolDownPerSecond.Eval(AfterShot) * FDt, MinHeat, MaxHeat);
		const float AfterTick = FMath::Clamp(H0 - P.HeatToCoolDownPerSecond.Eval(H0) * FDt, MinHeat, MaxHeat);
		R.TickFirstFrameHeat = FMath::Clamp(AfterTick + P.HeatToHeatPerShot.Eval(AfterTick), MinHeat, MaxHeat);
		if (const FTunerPIEFrame* F = Log.Frames.FindByPredicate([&](const FTunerPIEFrame& X) { return X.Frame == FireShots[0]->State.Frame; }))
		{
			R.MeasuredFirstFrameHeat = F->Heat;
		}
	}

	for (int32 i = 0; i < FireShots.Num(); ++i)
	{
		const FTunerPIEFrame& M = FireShots[i]->State;
		const FTunerShotSample& P = Sim.Shots[i];
		FTunerPIECompareRow& Row = R.Rows.AddDefaulted_GetRef();
		Row.ShotIndex = i + 1;
		Row.TimeSecs = Scenario.ShotTimesSecs[i];
		Row.MeasuredHeat = M.Heat;
		Row.PredictedHeat = P.Heat;
		Row.MeasuredAngle = M.Angle;
		Row.PredictedAngle = P.BaseSpreadAngle;
		Row.MeasuredFinal = M.FinalAngle;
		Row.PredictedFinal = P.FinalSpreadAngle;
		Row.bPredictedFirstShotAccuracy = P.bFirstShotAccuracy;
		Row.bFinalCompared = (i > 0);

		R.MaxHeatError = FMath::Max(R.MaxHeatError, FMath::Abs(M.Heat - P.Heat));
		if (Row.bFinalCompared)
		{
			R.MaxFinalError = FMath::Max(R.MaxFinalError, FMath::Abs(M.FinalAngle - P.FinalSpreadAngle));
			R.PredictedMultiplier = P.Multiplier;
		}
	}
	R.bPass = R.MaxHeatError <= HeatTolerance && R.MaxFinalError <= AngleTolerance;

	// 가정 판정.
	R.MeasuredMultiplier = Summary.FireMultiplier;
	R.MeasuredInterval = Summary.FireIntervalMean;
	FTunerFireScenario IntervalScenario;
	IntervalScenario.TickDeltaSecs = Dt;
	IntervalScenario.ShotCount = 2;
	IntervalScenario.PostFireSimSecs = 0.0;
	R.PredictedInterval = Spread::Simulate(Params.GetValue(), IntervalScenario).EffectiveFireIntervalSecs;
	R.MeasuredRecovery = Summary.RecoveryTimeSecs;
	R.PredictedRecovery = Sim.RecoveryTimeSecs;

	if (R.MeasuredFirstFrameHeat >= 0.0)
	{
		const double ErrFireFirst = FMath::Abs(R.MeasuredFirstFrameHeat - R.FireFirstFrameHeat);
		const double ErrTickFirst = FMath::Abs(R.MeasuredFirstFrameHeat - R.TickFirstFrameHeat);
		const bool bFireFirst = ErrFireFirst < ErrTickFirst;
		R.Verdicts.Add(FString::Printf(TEXT("틱 순서: 실측은 %s (첫 발 프레임 끝 heat 실측 %.4f, 발사→Tick 예측 %.4f, Tick→발사 예측 %.4f). 시뮬 설정(%s)과 %s"),
			bFireFirst ? TEXT("발사 → 무기 Tick") : TEXT("무기 Tick → 발사"),
			R.MeasuredFirstFrameHeat, R.FireFirstFrameHeat, R.TickFirstFrameHeat,
			Scenario.bTickBeforeFire ? TEXT("Tick→발사") : TEXT("발사→Tick"),
			Mark(bFireFirst != Scenario.bTickBeforeFire)));
	}
	else
	{
		R.Verdicts.Add(TEXT("틱 순서: 첫 발 프레임 기록이 없어 판정 불가"));
	}
	const bool bMultOk = FMath::IsNearlyEqual(R.MeasuredMultiplier, R.PredictedMultiplier, 1.0e-3);
	R.Verdicts.Add(FString::Printf(TEXT("정상 상태 배율: %s — 실측 %.4f, 계산 %.4f"), Mark(bMultOk), R.MeasuredMultiplier, R.PredictedMultiplier));
	if (bTapFire)
	{
		R.Verdicts.Add(FString::Printf(TEXT("연사 간격: 단발 무기라 입력 연타로 쏨(실측 평균 %.4fs) — 무기 값이 아니므로 판정 생략, 각도 비교는 실측 시각 재생이라 영향 없음"), R.MeasuredInterval));
	}
	else
	{
		const bool bIntervalOk = FMath::Abs(R.MeasuredInterval - R.PredictedInterval) <= Dt * 0.5;
		R.Verdicts.Add(FString::Printf(TEXT("연사 간격(기본 모델): %s — 실측 평균 %.4fs, 예측 %.4fs"), Mark(bIntervalOk), R.MeasuredInterval, R.PredictedInterval));
	}
	if (R.MeasuredRecovery >= 0.0)
	{
		const bool bRecoveryOk = FMath::Abs(R.MeasuredRecovery - R.PredictedRecovery) <= Dt + 1.0e-6;
		R.Verdicts.Add(FString::Printf(TEXT("회복 시간: %s — 실측 %.4fs, 예측 %.4fs"), Mark(bRecoveryOk), R.MeasuredRecovery, R.PredictedRecovery));
	}
	R.Verdicts.Add(bFixedDt
		? FString::Printf(TEXT("프레임: 고정 dt %.4fs"), Dt)
		: FString::Printf(TEXT("프레임: dt가 일정하지 않음(%.4f~%.4f) → 평균 %.4fs로 근사, 오차가 커질 수 있음"), DtMin, DtMax, Dt));
	R.Verdicts.Add(TEXT("첫 발: Debug 배율에 첫 발 정확도(0)가 반영되지 않아 최종 각도 비교에서 제외(heat는 비교)"));

	// 마크다운.
	FString& Md = R.Markdown;
	Md = FString::Printf(TEXT("### PIE 검증: %s (%s, %d발) — **%s**\n"), *R.WeaponId.ToString(), bAiming ? TEXT("조준") : TEXT("비조준"),
		FireShots.Num(), R.bPass ? TEXT("통과") : TEXT("불일치"));
	Md += FString::Printf(TEXT("시뮬레이터 예측(실측 사격 시각 재생) vs PIE `Debug_CurrentSpreadAngle × Debug_CurrentSpreadAngleMultiplier`. 허용 오차 heat %.0e, 각도 %.2f°\n\n"),
		HeatTolerance, AngleTolerance);
	for (const TPair<FString, double>& Pair : ParamOverrides)
	{
		Md += FString::Printf(TEXT("- PIE 무기 인스턴스 덮어쓰기(에셋은 그대로, 시뮬에도 같은 값): `%s` = %.4f\n"), *Pair.Key, Pair.Value);
	}
	for (const FString& V : R.Verdicts)
	{
		Md += FString::Printf(TEXT("- %s\n"), *V);
	}
	Md += TEXT("\n| 발 | 시각 | heat 실측 | heat 예측 | 각도 실측 | 각도 예측 | 최종 실측 | 최종 예측 |\n|---:|---:|---:|---:|---:|---:|---:|---:|\n");
	for (const FTunerPIECompareRow& Row : R.Rows)
	{
		Md += FString::Printf(TEXT("| %d | %.3f | %.3f | %.3f | %.3f° | %.3f° | %s | %s |\n"),
			Row.ShotIndex, Row.TimeSecs, Row.MeasuredHeat, Row.PredictedHeat, Row.MeasuredAngle, Row.PredictedAngle,
			*FString::Printf(TEXT("%.3f°"), Row.MeasuredFinal),
			Row.bFinalCompared ? *FString::Printf(TEXT("%.3f°"), Row.PredictedFinal)
				: *FString::Printf(TEXT("(제외) %.3f°"), Row.PredictedFinal));
	}
	return MakeValue(MoveTemp(R));
}

TValueOrError<FTunerPIEDelayCheckReport, FString> CompareDelayRuns(const FTunerPIESpreadLog& Base, const FTunerPIESpreadLog& Override,
	double OverrideDelaySecs, bool bAiming)
{
	using namespace CompareDetail;
	static const FString DelayPath = TEXT("SpreadRecoveryCooldownDelay");

	const TArray<const FTunerPIEShot*> BaseShots = GetFireShots(Base);
	const TArray<const FTunerPIEShot*> OverShots = GetFireShots(Override);
	if (BaseShots.Num() < 1 || BaseShots.Num() != OverShots.Num())
	{
		return MakeError(FString::Printf(TEXT("두 실행의 사격 수가 다르거나 없음(기준 %d, 변경 %d)"), BaseShots.Num(), OverShots.Num()));
	}

	FTunerPIEDelayCheckReport R;
	R.WeaponId = FindWeaponId(Override.WeaponClass);
	if (R.WeaponId.IsNone() || FindWeaponId(Base.WeaponClass) != R.WeaponId)
	{
		return MakeError(FString::Printf(TEXT("두 실행의 무기가 다르거나 지원하지 않음(%s, %s)"), *Base.WeaponClass, *Override.WeaponClass));
	}
	TValueOrError<FTunerSpreadParams, FString> BaseParams = Spread::ReadSpreadParams(R.WeaponId);
	if (BaseParams.HasError())
	{
		return MakeError(BaseParams.StealError());
	}
	R.BaseDelaySecs = BaseParams.GetValue().SpreadRecoveryCooldownDelay;
	R.OverrideDelaySecs = OverrideDelaySecs;

	// 사격 직전 heat(발별).
	for (int32 i = 0; i < BaseShots.Num(); ++i)
	{
		R.MaxShotHeatDiff = FMath::Max(R.MaxShotHeatDiff, FMath::Abs(BaseShots[i]->State.Heat - OverShots[i]->State.Heat));
	}

	// 마지막 발 이후 회복 곡선: 같은 순번 프레임끼리.
	const TArray<const FTunerPIEFrame*> BaseAfter = GetFramesAfter(Base, BaseShots.Last()->State.Frame);
	const TArray<const FTunerPIEFrame*> OverAfter = GetFramesAfter(Override, OverShots.Last()->State.Frame);
	R.ComparedFrames = FMath::Min(BaseAfter.Num(), OverAfter.Num());
	for (int32 i = 0; i < R.ComparedFrames; ++i)
	{
		R.MaxRecoveryHeatDiff = FMath::Max(R.MaxRecoveryHeatDiff, FMath::Abs(BaseAfter[i]->Heat - OverAfter[i]->Heat));
	}
	R.BaseRecovery = Summarize(Base).RecoveryTimeSecs;
	R.OverrideRecovery = Summarize(Override).RecoveryTimeSecs;

	// 변경 값으로 시뮬: 실제 Lyra 동작 vs 버그 수정 가정.
	TMap<FString, double> Overrides;
	Overrides.Add(DelayPath, OverrideDelaySecs);
	TValueOrError<FTunerSpreadParams, FString> OverParams = ReadParamsWithOverrides(R.WeaponId, Overrides);
	if (OverParams.HasError())
	{
		return MakeError(OverParams.StealError());
	}
	const double Dt = GetDt(Override);
	FTunerFireScenario Scenario = MakeReplayScenario(OverShots, Dt, bAiming);
	Scenario.PostFireSimSecs = OverrideDelaySecs + 10.0;
	Scenario.RecoveryMode = ETunerSpreadRecoveryMode::LyraActual;
	R.PredictedActualRecovery = Spread::Simulate(OverParams.GetValue(), Scenario).RecoveryTimeSecs;
	Scenario.RecoveryMode = ETunerSpreadRecoveryMode::FixedLastFireTime;
	R.PredictedFixedRecovery = Spread::Simulate(OverParams.GetValue(), Scenario).RecoveryTimeSecs;

	// 판정: 실측 두 곡선이 같고, 수정됐다면 회복이 한 틱 넘게 늦어졌어야 한다.
	const bool bSameCurves = R.ComparedFrames >= 30 && R.MaxShotHeatDiff <= HeatTolerance && R.MaxRecoveryHeatDiff <= HeatTolerance;
	const bool bFixWouldDiffer = R.PredictedFixedRecovery < 0.0 || R.OverrideRecovery < 0.0
		|| R.PredictedFixedRecovery > R.OverrideRecovery + Dt + 1.0e-6;
	R.bDelayIgnored = bSameCurves && bFixWouldDiffer;

	auto Secs = [](double V) { return V >= 0.0 ? FString::Printf(TEXT("%.4fs"), V) : FString(TEXT("미복귀")); };
	FString& Md = R.Markdown;
	Md = FString::Printf(TEXT("### delay 버그 PIE 재현: %s — **%s**\n"), *R.WeaponId.ToString(),
		R.bDelayIgnored ? TEXT("재현됨(delay 무시)") : (bSameCurves ? TEXT("곡선 같음, 판정 보류") : TEXT("재현 안 됨(곡선 다름)")));
	Md += FString::Printf(TEXT("`SpreadRecoveryCooldownDelay`를 에셋 값 %.3fs → PIE 무기 인스턴스만 %.3fs로 바꿔 같은 조건(%d발)으로 쏨. 에셋은 그대로.\n\n"),
		R.BaseDelaySecs, R.OverrideDelaySecs, BaseShots.Num());
	Md += TEXT("| 항목 | 기준(에셋 값) | 변경 |\n|---|---:|---:|\n");
	Md += FString::Printf(TEXT("| delay | %.3fs | %.3fs |\n"), R.BaseDelaySecs, R.OverrideDelaySecs);
	Md += FString::Printf(TEXT("| 실측 회복 시간 | %s | %s |\n"), *Secs(R.BaseRecovery), *Secs(R.OverrideRecovery));
	Md += FString::Printf(TEXT("| 시뮬 예측(실제 Lyra 동작) | | %s |\n"), *Secs(R.PredictedActualRecovery));
	Md += FString::Printf(TEXT("| 시뮬 예측(버그 수정 가정: 마지막 발 기준 delay) | | %s |\n\n"), *Secs(R.PredictedFixedRecovery));
	Md += FString::Printf(TEXT("- 사격 직전 heat 발별 최대 차이: %.6f\n"), R.MaxShotHeatDiff);
	Md += FString::Printf(TEXT("- 마지막 발 이후 %d프레임 heat 최대 차이: %.6f (허용 %.0e)\n"), R.ComparedFrames, R.MaxRecoveryHeatDiff, HeatTolerance);
	Md += TEXT("- 원인: `LastFireTime`이 대입되지 않아 `TimeSince(LastFireTime)` = 월드 시간 > delay가 항상 참 → 매 틱 회복(`LyraRangedWeaponInstance.cpp:148-157`, `.h:194`)\n");
	return MakeValue(MoveTemp(R));
}
}

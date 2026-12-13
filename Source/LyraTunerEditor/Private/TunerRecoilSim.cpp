#include "TunerRecoilSim.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "TunerChangeOps.h"
#include "TunerCombatProfile.h"
#include "TunerGrounding.h"
#include "TunerRecoilSimInternal.h"
#include "TunerScalarSearch.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerRecoilSim)

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerRecoil, Log, All);

namespace LyraTunerRecoilSimImpl
{
	/** 프로필 프로퍼티 이름 -> 파라미터 필드. 반동 스탯 5개만. */
	float* FindField(FTunerRecoilParams& Params, const FString& PropertyPath)
	{
		if (PropertyPath == TEXT("VerticalKickDeg"))       { return &Params.VerticalKickDeg; }
		if (PropertyPath == TEXT("HorizontalKickDeg"))     { return &Params.HorizontalKickDeg; }
		if (PropertyPath == TEXT("FirstShotScale"))        { return &Params.FirstShotScale; }
		if (PropertyPath == TEXT("RecoveryDelay"))         { return &Params.RecoveryDelay; }
		if (PropertyPath == TEXT("RecoveryRateDegPerSec")) { return &Params.RecoveryRateDegPerSec; }
		return nullptr;
	}

	bool IsAngleMetric(ETunerRecoilMetric Metric)
	{
		return Metric == ETunerRecoilMetric::AccumVerticalAtShot || Metric == ETunerRecoilMetric::HorizontalSwayWidth;
	}

	FString FormatValue(ETunerRecoilMetric Metric, double Value)
	{
		return IsAngleMetric(Metric) ? FString::Printf(TEXT("%.3f°"), Value) : FString::Printf(TEXT("%.2fs"), Value);
	}

	FString FormatEval(ETunerRecoilMetric Metric, const FTunerMetricEval& Eval)
	{
		return Eval.bValid ? FormatValue(Metric, Eval.Value) : FString(TEXT("없음"));
	}

	FString MetricName(const FTunerRecoilTargetSpec& Spec)
	{
		switch (Spec.Metric)
		{
		case ETunerRecoilMetric::AccumVerticalAtShot: return FString::Printf(TEXT("%d발 누적 수직 반동"), Spec.ShotCount);
		case ETunerRecoilMetric::HorizontalSwayWidth: return FString::Printf(TEXT("%d발 수평 흔들림 폭"), Spec.ShotCount);
		case ETunerRecoilMetric::RecoveryTime:        return FString::Printf(TEXT("%d발 뒤 회복 시간"), Spec.ShotCount);
		case ETunerRecoilMetric::BurstCycleTime:      return TEXT("점사 1회 시간(첫 발 ~ 다음 점사 가능, 탭 가정)");
		}
		return TEXT("?");
	}

	FString TargetCell(const FTunerRecoilTargetSpec& Spec)
	{
		const TCHAR* Op = Spec.Compare == ETunerCompare::LessEqual ? TEXT("≤") : Spec.Compare == ETunerCompare::GreaterEqual ? TEXT("≥") : TEXT("≈");
		FString Cell = FString::Printf(TEXT("%s %s"), Op, *FormatValue(Spec.Metric, Spec.Target));
		if (Spec.Tolerance > 0.0)
		{
			Cell += FString::Printf(TEXT(" ± %s"), *FormatValue(Spec.Metric, Spec.Tolerance));
		}
		return Cell;
	}

	FString PassMark(const FTunerMetricEval& Eval)
	{
		return Eval.bPass ? TEXT("통과") : TEXT("불통과");
	}

	/** 지표 3개를 한 번에 계산한다(표용). */
	void AppendMetricsRow(FString& Out, const TCHAR* Label, const FTunerRecoilSimResult& Sim, int32 ShotCount)
	{
		FTunerRecoilTargetSpec S;
		S.ShotCount = ShotCount;
		S.Metric = ETunerRecoilMetric::AccumVerticalAtShot;
		const FTunerMetricEval V = LyraTuner::Recoil::EvaluateMetric(Sim, S);
		S.Metric = ETunerRecoilMetric::HorizontalSwayWidth;
		const FTunerMetricEval H = LyraTuner::Recoil::EvaluateMetric(Sim, S);
		S.Metric = ETunerRecoilMetric::RecoveryTime;
		const FTunerMetricEval R = LyraTuner::Recoil::EvaluateMetric(Sim, S);
		Out += FString::Printf(TEXT("| %s | %s | %s | %s |\n"), Label,
			*FormatEval(ETunerRecoilMetric::AccumVerticalAtShot, V), *FormatEval(ETunerRecoilMetric::HorizontalSwayWidth, H),
			*(R.bValid ? FormatEval(ETunerRecoilMetric::RecoveryTime, R) : FString(TEXT("회복 안 됨"))));
	}

	/** 점사 한 줄(점사 끔이면 그렇게 적는다). */
	FString FormatBurstLine(const TCHAR* Label, const FTunerRecoilSimResult& Sim)
	{
		if (Sim.BurstCount <= 0)
		{
			return FString::Printf(TEXT("- 점사(%s): 끔\n"), Label);
		}
		TArray<FString> Unblocks;
		for (const double T : Sim.BurstUnblockTimesSecs)
		{
			Unblocks.Add(FString::Printf(TEXT("%.3fs"), T));
		}
		return FString::Printf(TEXT("- 점사(%s): %d발, 점사 안 간격 %.4fs, 쿨다운 %.2fs, 점사 1회 시간 %s, 해제 시각 %s\n"), Label, Sim.BurstCount,
			Sim.BurstShotIntervalSecs, Sim.BurstCooldownSecs,
			Sim.BurstCycleTimeSecs >= 0.0 ? *FString::Printf(TEXT("%.3fs"), Sim.BurstCycleTimeSecs) : TEXT("없음(점사를 끝까지 못 쏨)"),
			Unblocks.IsEmpty() ? TEXT("-") : *FString::Join(Unblocks, TEXT(", ")));
	}

	FString FormatSimMarkdown(FName WeaponId, const FString& ProfilePath, const FTunerRecoilSimResult& Sim)
	{
		const int32 N = Sim.Shots.Num();
		FString Out = FString::Printf(TEXT("### %s 반동 %d발 (프로필 %s)\n\n"), *WeaponId.ToString(), N, *ProfilePath);
		Out += TEXT("| | 누적 수직 | 수평 흔들림 폭 | 회복 시간 |\n|---|---:|---:|---:|\n");
		AppendMetricsRow(Out, TEXT("지표"), Sim, N);
		Out += TEXT("\n") + FormatBurstLine(TEXT("현재"), Sim);
		Out += TEXT("\n| 발 | 시각 | 킥 pitch | 킥 yaw | 누적 pitch | 누적 yaw |\n|---:|---:|---:|---:|---:|---:|\n");
		for (const FTunerRecoilShot& Shot : Sim.Shots)
		{
			Out += FString::Printf(TEXT("| %d | %.3fs | %.3f° | %+.3f° | %.3f° | %+.3f° |\n"),
				Shot.ShotIndex, Shot.TimeSecs, Shot.KickPitch, Shot.KickYaw, Shot.AccumPitch, Shot.AccumYaw);
		}
		Out += TEXT("\n가정:\n");
		for (const FString& A : Sim.Assumptions)
		{
			Out += FString::Printf(TEXT("- %s\n"), *A);
		}
		return Out;
	}

	FString FormatSearchMarkdown(const FTunerRecoilSearchResult& R, const FTunerRecoilTargetSpec& Spec)
	{
		const TCHAR* Outcome = R.bAlreadySatisfied ? TEXT("이미 충족") : R.bFound ? TEXT("제안") : TEXT("해 없음");
		FString Out = FString::Printf(TEXT("### %s: %.2f → %.2f (%s)\n"), *R.StatId.ToString(), R.CurrentValue, R.CandidateValue, Outcome);
		Out += FString::Printf(TEXT("목표: %s %s / 발사 간격 %.4fs(실효)\n%s\n"), *MetricName(Spec), *TargetCell(Spec),
			R.BeforeSim.EffectiveFireIntervalSecs, *R.Message);
		if (const FTunerStatDesc* Desc = FTunerStatRegistry::Find(R.StatId))
		{
			Out += FString::Printf(TEXT("안전 범위: [%.2f, %.2f] / 적용 후 조치: %s\n"), Desc->Min, Desc->Max, *LyraTuner::DescribePostApply(Desc->PostApply));
		}
		Out += TEXT("\n| 지표 | 변경 전 | 변경 후 | 목표 | 통과(전 → 후) |\n|---|---:|---:|---:|---|\n");
		Out += FString::Printf(TEXT("| %s | %s | %s | %s | %s → %s |\n\n"), *MetricName(Spec),
			*FormatEval(Spec.Metric, R.Before), *FormatEval(Spec.Metric, R.After), *TargetCell(Spec), *PassMark(R.Before), *PassMark(R.After));

		Out += TEXT("| 전체 지표 | 누적 수직 | 수평 흔들림 폭 | 회복 시간 |\n|---|---:|---:|---:|\n");
		AppendMetricsRow(Out, TEXT("변경 전"), R.BeforeSim, Spec.ShotCount);
		AppendMetricsRow(Out, TEXT("변경 후"), R.AfterSim, Spec.ShotCount);
		if (R.BeforeSim.BurstCount > 0 || R.AfterSim.BurstCount > 0)
		{
			Out += TEXT("\n") + FormatBurstLine(TEXT("변경 전"), R.BeforeSim) + FormatBurstLine(TEXT("변경 후"), R.AfterSim);
		}

		Out += TEXT("\n| 발 | 누적 pitch 전 | 누적 pitch 후 | 누적 yaw 전 | 누적 yaw 후 |\n|---:|---:|---:|---:|---:|\n");
		const int32 Rows = FMath::Max(R.BeforeSim.Shots.Num(), R.AfterSim.Shots.Num());
		for (int32 i = 0; i < Rows; ++i)
		{
			auto Pitch = [i](const FTunerRecoilSimResult& Sim) { return Sim.Shots.IsValidIndex(i) ? FString::Printf(TEXT("%.3f°"), Sim.Shots[i].AccumPitch) : FString(TEXT("-")); };
			auto Yaw = [i](const FTunerRecoilSimResult& Sim) { return Sim.Shots.IsValidIndex(i) ? FString::Printf(TEXT("%+.3f°"), Sim.Shots[i].AccumYaw) : FString(TEXT("-")); };
			Out += FString::Printf(TEXT("| %d | %s | %s | %s | %s |\n"), i + 1, *Pitch(R.BeforeSim), *Pitch(R.AfterSim), *Yaw(R.BeforeSim), *Yaw(R.AfterSim));
		}
		Out += TEXT("\n가정:\n");
		for (const FString& A : R.BeforeSim.Assumptions)
		{
			Out += FString::Printf(TEXT("- %s\n"), *A);
		}
		return Out;
	}

	FString Summarize(const FTunerRecoilSearchResult& R, const FTunerRecoilTargetSpec& Spec)
	{
		return FString::Printf(TEXT("%s %s → %s (목표 %s, 시뮬레이터 기준)"), *MetricName(Spec),
			*FormatEval(Spec.Metric, R.Before), *FormatEval(Spec.Metric, R.After), *TargetCell(Spec));
	}

	/** /LyraTuner/ 아래 전투 프로필을 모두 불러온다(에셋 읽기만). */
	TArray<const UTunerCombatProfile*> LoadAllProfiles()
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.ClassPaths.Add(UTunerCombatProfile::StaticClass()->GetClassPathName());
		Filter.PackagePaths.Add(TEXT("/LyraTuner"));
		Filter.bRecursivePaths = true;
		TArray<FAssetData> Assets;
		Registry.GetAssets(Filter, Assets);

		TArray<const UTunerCombatProfile*> Profiles;
		for (const FAssetData& Asset : Assets)
		{
			if (const UTunerCombatProfile* Profile = Cast<UTunerCombatProfile>(Asset.GetAsset()))
			{
				Profiles.Add(Profile);
			}
		}
		return Profiles;
	}

	/** 무기 Id의 발사 시각을 탄퍼짐 시뮬의 (ceil+1)프레임 모델에서 가져온다. */
	TValueOrError<FTunerSpreadSimResult, FString> ShotTimesFromSpreadSim(FName WeaponId, int32 ShotCount, double FireIntervalSecs)
	{
		TValueOrError<FTunerSpreadParams, FString> Spread = LyraTuner::Spread::ReadSpreadParams(WeaponId);
		if (Spread.HasError())
		{
			return MakeError(Spread.StealError());
		}
		FTunerFireScenario Scenario;
		// 점사 안 간격을 알려면 2발 이상 필요
		Scenario.ShotCount = FMath::Max(2, ShotCount);
		Scenario.FireIntervalSecs = FireIntervalSecs;
		Scenario.PostFireSimSecs = 0.0;
		return MakeValue(LyraTuner::Spread::Simulate(Spread.GetValue(), Scenario));
	}

	TArray<double> ShotTimes(const FTunerSpreadSimResult& Sim)
	{
		TArray<double> Times;
		for (const FTunerShotSample& Shot : Sim.Shots)
		{
			Times.Add(Shot.TimeSecs);
		}
		return Times;
	}

	TValueOrError<void, FString> CheckShotCount(int32 ShotCount)
	{
		if (ShotCount < 1 || ShotCount > LyraTuner::RecoilInternal::MaxShotCount)
		{
			return MakeError(FString::Printf(TEXT("ShotCount must be 1 ~ %d (got %d)"), LyraTuner::RecoilInternal::MaxShotCount, ShotCount));
		}
		return MakeValue();
	}
}

// ---------------------------------------------------------------------------
// 순수 함수

TValueOrError<double, FString> LyraTuner::RecoilInternal::GetParam(const FTunerRecoilParams& Params, const FString& PropertyPath)
{
	FTunerRecoilParams Copy = Params;
	const float* Field = LyraTunerRecoilSimImpl::FindField(Copy, PropertyPath);
	if (!Field)
	{
		return MakeError(FString::Printf(TEXT("Recoil sim does not model property '%s'"), *PropertyPath));
	}
	return MakeValue(static_cast<double>(*Field));
}

TValueOrError<void, FString> LyraTuner::RecoilInternal::SetParam(FTunerRecoilParams& Params, const FString& PropertyPath, double Value)
{
	float* Field = LyraTunerRecoilSimImpl::FindField(Params, PropertyPath);
	if (!Field)
	{
		return MakeError(FString::Printf(TEXT("Recoil sim does not model property '%s'"), *PropertyPath));
	}
	*Field = static_cast<float>(Value);
	return MakeValue();
}

TArray<double> LyraTuner::RecoilInternal::MakeShotTimes(int32 ShotCount, int32 TicksPerShot, double TickDeltaSecs)
{
	TArray<double> Times;
	for (int32 i = 0; i < ShotCount; ++i)
	{
		Times.Add(static_cast<double>(i) * TicksPerShot * TickDeltaSecs);
	}
	return Times;
}

FTunerRecoilSimResult LyraTuner::RecoilInternal::Simulate(const FTunerRecoilParams& Params, TConstArrayView<double> ShotTimesSecs, double TickDeltaSecs,
	TArray<FVector2D>* OutTickAccum)
{
	if (OutTickAccum)
	{
		OutTickAccum->Reset();
	}
	FTunerRecoilSimResult Result;
	const double Dt = TickDeltaSecs > 0.0 ? TickDeltaSecs : 1.0 / 60.0;
	if (ShotTimesSecs.Num() >= 2)
	{
		Result.EffectiveFireIntervalSecs = ShotTimesSecs[1] - ShotTimesSecs[0];
	}
	Result.Assumptions.Add(TEXT("반동 수식은 런타임과 같은 FTunerRecoilModel(킥·회복, 시드·발 번호로 결정)"));
	Result.Assumptions.Add(TEXT("같은 프레임에서 발사(커밋 킥) 뒤 subsystem 틱 회복(PC 틱 TG_PrePhysics -> TickObjects LevelTick.cpp:1821)"));
	Result.Assumptions.Add(TEXT("플레이어 마우스 입력·pitch 한계 없음"));
	if (ShotTimesSecs.IsEmpty())
	{
		return Result;
	}

	// 발 시각을 틱 번호로 바꾼다(시각은 틱 경계 값).
	TArray<int64> ShotTicks;
	for (const double T : ShotTimesSecs)
	{
		ShotTicks.Add(FMath::RoundToInt64(T / Dt));
	}
	const int64 LastShotTick = ShotTicks.Last();
	const int64 EndTick = LastShotTick + FMath::CeilToInt64(PostFireSimSecs / Dt);

	FTunerRecoilState State;
	int32 NextShot = 0;
	double LastShotWorldTime = 0.0;
	for (int64 Tick = 0; Tick <= EndTick; ++Tick)
	{
		const double Now = StartWorldTimeSecs + Tick * Dt;
		while (NextShot < ShotTicks.Num() && ShotTicks[NextShot] <= Tick)
		{
			const double PrePitch = State.AccumPitch;
			const double PreYaw = State.AccumYaw;
			const FVector2D Kick = FTunerRecoilModel::ApplyShot(Params, State, Now);
			FTunerRecoilShot& Shot = Result.Shots.AddDefaulted_GetRef();
			Shot.PreAccumPitch = PrePitch;
			Shot.PreAccumYaw = PreYaw;
			Shot.ShotIndex = Result.Shots.Num();
			Shot.TimeSecs = Tick * Dt;
			Shot.KickPitch = Kick.X;
			Shot.KickYaw = Kick.Y;
			Shot.AccumPitch = State.AccumPitch;
			Shot.AccumYaw = State.AccumYaw;
			LastShotWorldTime = Now;
			++NextShot;
		}
		// 첫 틱은 이전 프레임이 없으므로 회복 없음(subsystem도 묶은 뒤 다음 틱부터).
		if (Tick > 0)
		{
			FTunerRecoilModel::Recover(Params, State, Now, Dt);
		}
		if (OutTickAccum)
		{
			OutTickAccum->Emplace(State.AccumPitch, State.AccumYaw);
		}
		if (NextShot == ShotTicks.Num() && State.ShotIndex == 0)
		{
			Result.RecoveryTimeSecs = Now - LastShotWorldTime;
			break;
		}
	}
	return Result;
}

TValueOrError<double, FString> LyraTuner::RecoilInternal::GetCombatParam(const FCombatSimParams& Params, const FString& PropertyPath)
{
	if (PropertyPath == TEXT("BurstCount"))
	{
		return MakeValue(static_cast<double>(Params.Burst.BurstCount));
	}
	if (PropertyPath == TEXT("BurstCooldown"))
	{
		return MakeValue(static_cast<double>(Params.Burst.BurstCooldown));
	}
	return GetParam(Params.Recoil, PropertyPath);
}

TValueOrError<void, FString> LyraTuner::RecoilInternal::SetCombatParam(FCombatSimParams& Params, const FString& PropertyPath, double Value)
{
	if (PropertyPath == TEXT("BurstCount"))
	{
		// 런타임 프로퍼티가 int32라 정수로 반올림(탐색 격자용. 변경안은 StatDesc bInteger로 정수만 받고, 접근기 쓰기도 소수를 거부)
		Params.Burst.BurstCount = static_cast<int32>(FMath::RoundToInt64(Value));
		return MakeValue();
	}
	if (PropertyPath == TEXT("BurstCooldown"))
	{
		Params.Burst.BurstCooldown = static_cast<float>(Value);
		return MakeValue();
	}
	return SetParam(Params.Recoil, PropertyPath, Value);
}

FTunerRecoilSimResult LyraTuner::RecoilInternal::SimulateCombat(const FCombatSimParams& Params, TConstArrayView<double> BaseShotTimesSecs,
	int32 ShotCount, double TickDeltaSecs, TArray<FVector2D>* OutTickAccum)
{
	const double Dt = TickDeltaSecs > 0.0 ? TickDeltaSecs : 1.0 / 60.0;
	if (!Params.Burst.IsEnabled())
	{
		const int32 N = FMath::Clamp(ShotCount, 0, BaseShotTimesSecs.Num());
		return Simulate(Params.Recoil, BaseShotTimesSecs.Left(N), Dt, OutTickAccum);
	}
	const int32 TicksPerShot = BaseShotTimesSecs.Num() >= 2
		? FMath::Max(1, static_cast<int32>(FMath::RoundToInt64((BaseShotTimesSecs[1] - BaseShotTimesSecs[0]) / Dt)))
		: 1;
	// 점사 재활성화는 어빌리티가 끝난 그 프레임(subsystem 틱이 타이머 뒤)에 일어나 기본 간격((ceil+1)프레임)보다 1프레임 짧다
	// (PIE 실측 라이플 0.1333s = 8프레임 vs 기본 9프레임, run_20261211_123313; S1 권총도 0.1333s).
	const int32 BurstTicksPerShot = FMath::Max(1, TicksPerShot - 1);
	const FTunerBurstSchedule Schedule = TunerMakeBurstSchedule(Params.Burst, ShotCount, BurstTicksPerShot, Dt);
	FTunerRecoilSimResult Result = Simulate(Params.Recoil, Schedule.ShotTimesSecs, Dt, OutTickAccum);
	Result.EffectiveFireIntervalSecs = TicksPerShot * Dt;
	Result.BurstShotIntervalSecs = BurstTicksPerShot * Dt;
	Result.BurstCount = Params.Burst.BurstCount;
	Result.BurstCooldownSecs = Params.Burst.BurstCooldown;
	Result.BurstUnblockTimesSecs = Schedule.UnblockTimesSecs;
	Result.BurstCycleTimeSecs = Schedule.FirstCycleSecs;
	Result.Assumptions.Add(TEXT("점사(FTunerBurstGate, 런타임과 같은 전이): 쿨다운은 마지막 발부터, 해제는 입력을 뗀 뒤. 탭 입력 가정(첫 발 프레임 뒤로 뗌, 해제 다음 틱에 다시 누름)"));
	Result.Assumptions.Add(TEXT("점사 안 간격 = 기본 발사 간격 - 1프레임(재활성화가 어빌리티 끝 프레임에 일어남, PIE 확인), 다음 점사 첫 발 = max(해제 틱 + 1, 마지막 발 + 점사 간격)"));
	return Result;
}

TValueOrError<FTunerRecoilSearchResult, FString> LyraTuner::RecoilInternal::SearchCombatParam(const FCombatSimParams& Params,
	TConstArrayView<double> BaseShotTimesSecs, double TickDeltaSecs, const FString& PropertyPath, double Min, double Max, const FTunerRecoilTargetSpec& Spec)
{
	using namespace LyraTuner::ScalarSearch;

	TValueOrError<double, FString> CurrentRead = GetCombatParam(Params, PropertyPath);
	if (CurrentRead.HasError())
	{
		return MakeError(CurrentRead.StealError());
	}
	if (!(Min < Max))
	{
		return MakeError(FString::Printf(TEXT("Invalid range [%g, %g]"), Min, Max));
	}
	TValueOrError<void, FString> CountOk = LyraTunerRecoilSimImpl::CheckShotCount(Spec.ShotCount);
	if (CountOk.HasError())
	{
		return MakeError(CountOk.StealError());
	}

	FTunerRecoilSearchResult Result;
	Result.CurrentValue = CurrentRead.GetValue();

	auto Probe = [&](double Value) -> TProbe<FTunerRecoilSimResult>
	{
		FCombatSimParams Copy = Params;
		(void)SetCombatParam(Copy, PropertyPath, Value);
		TProbe<FTunerRecoilSimResult> P;
		P.Value = Value;
		P.Sim = SimulateCombat(Copy, BaseShotTimesSecs, Spec.ShotCount, TickDeltaSecs);
		P.Eval = LyraTuner::Recoil::EvaluateMetric(P.Sim, Spec);
		++Result.Evaluations;
		return P;
	};
	auto Distance = [&Spec](const FTunerMetricEval& Eval) { return DistanceToGoal(Eval, Spec.Compare, Spec.Target, Spec.Tolerance); };

	TOutcome<FTunerRecoilSimResult> Out;
	if (PropertyPath == TEXT("BurstCount"))
	{
		// 정수 스탯: 범위 안 정수를 모두 훑는다(이분 탐색이 정수 사이 값을 내지 않게).
		Out.Before = Probe(Result.CurrentValue);
		if (Out.Before.Eval.bPass)
		{
			Out.bFound = true;
			Out.bAlreadySatisfied = true;
			Out.Chosen = Out.Before;
			Out.Message = TEXT("현재 값이 이미 목표를 만족한다. 바꿀 필요 없음.");
		}
		else
		{
			const int64 Lo = FMath::CeilToInt64(Min - 1.0e-9);
			const int64 Hi = FMath::FloorToInt64(Max + 1.0e-9);
			TOptional<TProbe<FTunerRecoilSimResult>> BestPass;
			TOptional<TProbe<FTunerRecoilSimResult>> Closest;
			for (int64 V = Lo; V <= Hi; ++V)
			{
				TProbe<FTunerRecoilSimResult> P = Probe(static_cast<double>(V));
				const double Gap = FMath::Abs(P.Value - Result.CurrentValue);
				if (P.Eval.bPass && (!BestPass || Gap < FMath::Abs(BestPass->Value - Result.CurrentValue)))
				{
					BestPass = P;
				}
				const double D = Distance(P.Eval);
				if (!Closest || D < Distance(Closest->Eval))
				{
					Closest = P;
				}
			}
			if (BestPass)
			{
				Out.bFound = true;
				Out.Chosen = MoveTemp(*BestPass);
				Out.Message = FString::Printf(TEXT("%.0f → %.0f 로 바꾸면 목표를 만족한다(정수)."), Result.CurrentValue, Out.Chosen.Value);
			}
			else if (Closest)
			{
				Out.Chosen = MoveTemp(*Closest);
				Out.Message = FString::Printf(TEXT("안전 범위 [%.0f, %.0f] 안에서는 목표에 도달할 수 없다. 가장 가까운 값 %.0f (지표 %s)."),
					Min, Max, Out.Chosen.Value, Out.Chosen.Eval.bValid ? *FString::Printf(TEXT("%.3f"), Out.Chosen.Eval.Value) : TEXT("없음"));
			}
		}
	}
	else
	{
		Out = Run<FTunerRecoilSimResult>(Result.CurrentValue, Min, Max, Probe, Distance);
	}

	Result.Before = Out.Before.Eval;
	Result.BeforeSim = MoveTemp(Out.Before.Sim);
	Result.CandidateValue = Out.Chosen.Value;
	Result.After = Out.Chosen.Eval;
	Result.AfterSim = MoveTemp(Out.Chosen.Sim);
	Result.bFound = Out.bFound;
	Result.bAlreadySatisfied = Out.bAlreadySatisfied;
	Result.Message = MoveTemp(Out.Message);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<const UTunerCombatProfile*, FString> LyraTuner::RecoilInternal::SelectProfileForClass(
	TConstArrayView<const UTunerCombatProfile*> Profiles, const FString& InstanceClassPath)
{
	TArray<const UTunerCombatProfile*> Matches;
	for (const UTunerCombatProfile* Profile : Profiles)
	{
		if (Profile && !InstanceClassPath.IsEmpty() && Profile->WeaponInstanceClass.ToSoftObjectPath().ToString() == InstanceClassPath)
		{
			Matches.Add(Profile);
		}
	}
	if (Matches.IsEmpty())
	{
		return MakeError(FString::Printf(TEXT("No combat profile points to %s; recoil tuning is not available for this weapon"),
			InstanceClassPath.IsEmpty() ? TEXT("(unknown weapon)") : *InstanceClassPath));
	}
	if (Matches.Num() > 1)
	{
		TArray<FString> Names;
		for (const UTunerCombatProfile* P : Matches)
		{
			Names.Add(P->GetPathName());
		}
		return MakeError(FString::Printf(TEXT("%d combat profiles point to %s (%s); keep one"), Matches.Num(), *InstanceClassPath,
			*FString::Join(Names, TEXT(", "))));
	}
	return MakeValue(Matches[0]);
}

TValueOrError<const UTunerCombatProfile*, FString> LyraTuner::RecoilInternal::FindProfileForClassPath(const FString& InstanceClassPath)
{
	const TArray<const UTunerCombatProfile*> Profiles = LyraTunerRecoilSimImpl::LoadAllProfiles();
	return SelectProfileForClass(Profiles, InstanceClassPath);
}

TValueOrError<FTunerRecoilSearchResult, FString> LyraTuner::RecoilInternal::SearchParam(const FTunerRecoilParams& Params,
	TConstArrayView<double> ShotTimesSecs, double TickDeltaSecs, const FString& PropertyPath, double Min, double Max, const FTunerRecoilTargetSpec& Spec)
{
	using namespace LyraTuner::ScalarSearch;

	TValueOrError<double, FString> CurrentRead = GetParam(Params, PropertyPath);
	if (CurrentRead.HasError())
	{
		return MakeError(CurrentRead.StealError());
	}
	if (!(Min < Max))
	{
		return MakeError(FString::Printf(TEXT("Invalid range [%g, %g]"), Min, Max));
	}
	TValueOrError<void, FString> CountOk = LyraTunerRecoilSimImpl::CheckShotCount(Spec.ShotCount);
	if (CountOk.HasError())
	{
		return MakeError(CountOk.StealError());
	}
	if (ShotTimesSecs.Num() < Spec.ShotCount)
	{
		return MakeError(FString::Printf(TEXT("Need %d shot times (got %d)"), Spec.ShotCount, ShotTimesSecs.Num()));
	}

	FTunerRecoilSearchResult Result;
	Result.CurrentValue = CurrentRead.GetValue();

	auto Probe = [&](double Value) -> TProbe<FTunerRecoilSimResult>
	{
		FTunerRecoilParams Copy = Params;
		(void)SetParam(Copy, PropertyPath, Value);
		TProbe<FTunerRecoilSimResult> P;
		P.Value = Value;
		P.Sim = Simulate(Copy, ShotTimesSecs.Left(Spec.ShotCount), TickDeltaSecs);
		P.Eval = LyraTuner::Recoil::EvaluateMetric(P.Sim, Spec);
		++Result.Evaluations;
		return P;
	};
	auto Distance = [&Spec](const FTunerMetricEval& Eval) { return DistanceToGoal(Eval, Spec.Compare, Spec.Target, Spec.Tolerance); };

	TOutcome<FTunerRecoilSimResult> Out = Run<FTunerRecoilSimResult>(Result.CurrentValue, Min, Max, Probe, Distance);
	Result.Before = Out.Before.Eval;
	Result.BeforeSim = MoveTemp(Out.Before.Sim);
	Result.CandidateValue = Out.Chosen.Value;
	Result.After = Out.Chosen.Eval;
	Result.AfterSim = MoveTemp(Out.Chosen.Sim);
	Result.bFound = Out.bFound;
	Result.bAlreadySatisfied = Out.bAlreadySatisfied;
	Result.Message = MoveTemp(Out.Message);
	return MakeValue(MoveTemp(Result));
}

// ---------------------------------------------------------------------------
// 공개 API

FName LyraTuner::Recoil::GetAccessorType()
{
	static const FName Type(TEXT("CombatProfile"));
	return Type;
}

FTunerMetricEval LyraTuner::Recoil::EvaluateMetric(const FTunerRecoilSimResult& Result, const FTunerRecoilTargetSpec& Spec)
{
	FTunerMetricEval Eval;
	const int32 N = Spec.ShotCount;
	switch (Spec.Metric)
	{
	case ETunerRecoilMetric::AccumVerticalAtShot:
		if (N >= 1 && Result.Shots.IsValidIndex(N - 1))
		{
			Eval.bValid = true;
			Eval.Value = Result.Shots[N - 1].AccumPitch;
		}
		break;
	case ETunerRecoilMetric::HorizontalSwayWidth:
		if (N >= 1 && Result.Shots.Num() >= N)
		{
			// 시작 위치(0)도 흔들림 범위에 넣는다.
			double MinYaw = 0.0;
			double MaxYaw = 0.0;
			for (int32 i = 0; i < N; ++i)
			{
				MinYaw = FMath::Min(MinYaw, Result.Shots[i].AccumYaw);
				MaxYaw = FMath::Max(MaxYaw, Result.Shots[i].AccumYaw);
			}
			Eval.bValid = true;
			Eval.Value = MaxYaw - MinYaw;
		}
		break;
	case ETunerRecoilMetric::RecoveryTime:
		if (Result.RecoveryTimeSecs >= 0.0)
		{
			Eval.bValid = true;
			Eval.Value = Result.RecoveryTimeSecs;
		}
		break;
	case ETunerRecoilMetric::BurstCycleTime:
		// 점사 끔이거나 첫 점사를 끝까지 못 쏘면 지표 없음
		if (Result.BurstCount > 0 && Result.BurstCycleTimeSecs >= 0.0)
		{
			Eval.bValid = true;
			Eval.Value = Result.BurstCycleTimeSecs;
		}
		break;
	}
	Eval.bPass = LyraTuner::ScalarSearch::DistanceToGoal(Eval, Spec.Compare, Spec.Target, Spec.Tolerance) <= 0.0;
	return Eval;
}

TValueOrError<FString, FString> LyraTuner::Recoil::FindProfileForWeapon(FName WeaponId)
{
	const FString ClassPath = LyraTuner::Spread::GetInstanceClassPath(WeaponId);
	if (ClassPath.IsEmpty())
	{
		return MakeError(FString::Printf(TEXT("Unsupported weapon: %s"), *WeaponId.ToString()));
	}
	const TArray<const UTunerCombatProfile*> Profiles = LyraTunerRecoilSimImpl::LoadAllProfiles();
	TValueOrError<const UTunerCombatProfile*, FString> Selected = LyraTuner::RecoilInternal::SelectProfileForClass(Profiles, ClassPath);
	if (Selected.HasError())
	{
		return MakeError(FString::Printf(TEXT("%s: %s"), *WeaponId.ToString(), *Selected.GetError()));
	}
	return MakeValue(Selected.GetValue()->GetPathName());
}

TValueOrError<FTunerRecoilReport, FString> LyraTuner::Recoil::SimulateWeapon(FName WeaponId, int32 ShotCount, double FireIntervalSecs)
{
	return SimulateWeaponOverride(WeaponId, ShotCount, FireIntervalSecs, TMap<FString, double>());
}

TValueOrError<FTunerRecoilReport, FString> LyraTuner::Recoil::SimulateWeaponOverride(FName WeaponId, int32 ShotCount, double FireIntervalSecs,
	const TMap<FString, double>& PropertyOverrides)
{
	TValueOrError<void, FString> CountOk = LyraTunerRecoilSimImpl::CheckShotCount(ShotCount);
	if (CountOk.HasError())
	{
		return MakeError(CountOk.StealError());
	}
	TValueOrError<FString, FString> ProfilePath = FindProfileForWeapon(WeaponId);
	if (ProfilePath.HasError())
	{
		return MakeError(ProfilePath.StealError());
	}
	const UTunerCombatProfile* Profile = LoadObject<UTunerCombatProfile>(nullptr, *ProfilePath.GetValue());
	if (!Profile)
	{
		return MakeError(FString::Printf(TEXT("Cannot load combat profile %s"), *ProfilePath.GetValue()));
	}
	TValueOrError<FTunerSpreadSimResult, FString> Timing = LyraTunerRecoilSimImpl::ShotTimesFromSpreadSim(WeaponId, ShotCount, FireIntervalSecs);
	if (Timing.HasError())
	{
		return MakeError(Timing.StealError());
	}

	FTunerRecoilReport Report;
	Report.WeaponId = WeaponId;
	Report.ProfilePath = ProfilePath.GetValue();
	LyraTuner::RecoilInternal::FCombatSimParams Params;
	Params.Recoil = Profile->ToRecoilParams();
	Params.Burst = Profile->ToBurstParams();
	for (const TPair<FString, double>& Override : PropertyOverrides)
	{
		TValueOrError<void, FString> Set = LyraTuner::RecoilInternal::SetCombatParam(Params, Override.Key, Override.Value);
		if (Set.HasError())
		{
			return MakeError(Set.StealError());
		}
	}
	Report.Result = LyraTuner::RecoilInternal::SimulateCombat(Params, LyraTunerRecoilSimImpl::ShotTimes(Timing.GetValue()), ShotCount, 1.0 / 60.0);
	Report.Result.EffectiveFireIntervalSecs = Timing.GetValue().EffectiveFireIntervalSecs;
	Report.Markdown = LyraTunerRecoilSimImpl::FormatSimMarkdown(WeaponId, Report.ProfilePath, Report.Result);
	UE_LOG(LogLyraTunerRecoil, Log, TEXT("SimulateRecoil\n%s"), *Report.Markdown);
	return MakeValue(MoveTemp(Report));
}

TValueOrError<FTunerRecoilSearchResult, FString> LyraTuner::Recoil::SearchStatForTarget(FName StatId, const FTunerRecoilTargetSpec& Spec)
{
	const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
	if (!Desc)
	{
		return MakeError(FString::Printf(TEXT("Unknown stat: %s"), *StatId.ToString()));
	}
	if (Desc->AccessorType != GetAccessorType())
	{
		return MakeError(FString::Printf(TEXT("Stat %s is not a recoil stat (AccessorType %s); use SuggestForTarget for spread stats"),
			*StatId.ToString(), *Desc->AccessorType.ToString()));
	}
	TValueOrError<void, FString> CountOk = LyraTunerRecoilSimImpl::CheckShotCount(Spec.ShotCount);
	if (CountOk.HasError())
	{
		return MakeError(CountOk.StealError());
	}

	// 스탯의 프로필 -> 프로필이 가리키는 무기 인스턴스 클래스 -> 무기 Id(한 길).
	const UTunerCombatProfile* Profile = LoadObject<UTunerCombatProfile>(nullptr, *Desc->ObjectPath);
	if (!Profile)
	{
		return MakeError(FString::Printf(TEXT("Stat %s: combat profile not found at %s"), *StatId.ToString(), *Desc->ObjectPath));
	}
	const FString ClassPath = Profile->WeaponInstanceClass.ToSoftObjectPath().ToString();
	const FName WeaponId = LyraTuner::Spread::FindWeaponForObjectPath(ClassPath);
	if (WeaponId.IsNone())
	{
		return MakeError(FString::Printf(TEXT("Stat %s: profile %s points to %s, which is not a supported weapon"),
			*StatId.ToString(), *Desc->ObjectPath, *ClassPath));
	}
	// 같은 무기를 가리키는 프로필이 이 프로필 하나인지(런타임이 다른 프로필을 쓰면 튜닝이 무의미).
	TValueOrError<FString, FString> WeaponProfile = FindProfileForWeapon(WeaponId);
	if (WeaponProfile.HasError())
	{
		return MakeError(WeaponProfile.StealError());
	}
	if (WeaponProfile.GetValue() != Profile->GetPathName())
	{
		return MakeError(FString::Printf(TEXT("Stat %s: weapon %s uses profile %s, not %s"), *StatId.ToString(), *WeaponId.ToString(),
			*WeaponProfile.GetValue(), *Profile->GetPathName()));
	}

	TValueOrError<FTunerSpreadSimResult, FString> Timing = LyraTunerRecoilSimImpl::ShotTimesFromSpreadSim(WeaponId, Spec.ShotCount, Spec.FireIntervalSecs);
	if (Timing.HasError())
	{
		return MakeError(Timing.StealError());
	}
	LyraTuner::RecoilInternal::FCombatSimParams Params;
	Params.Recoil = Profile->ToRecoilParams();
	Params.Burst = Profile->ToBurstParams();
	TValueOrError<FTunerRecoilSearchResult, FString> Result = LyraTuner::RecoilInternal::SearchCombatParam(Params,
		LyraTunerRecoilSimImpl::ShotTimes(Timing.GetValue()), 1.0 / 60.0, Desc->PropertyPath, Desc->Min, Desc->Max, Spec);
	if (Result.HasValue())
	{
		FTunerRecoilSearchResult& R = Result.GetValue();
		R.StatId = StatId;
		R.BeforeSim.EffectiveFireIntervalSecs = Timing.GetValue().EffectiveFireIntervalSecs;
		R.AfterSim.EffectiveFireIntervalSecs = Timing.GetValue().EffectiveFireIntervalSecs;
	}
	return Result;
}

TValueOrError<FTunerRecoilSuggestion, FString> LyraTuner::Recoil::SuggestForTarget(FName StatId, const FTunerRecoilTargetSpec& Spec,
	const FString& Reason, const TArray<FString>& SourceIds)
{
	// 없는 출처는 탐색 전에 거부한다.
	TValueOrError<TArray<FTunerSourceRef>, FString> Sources = LyraTuner::Grounding::ResolveSources(SourceIds);
	if (Sources.HasError())
	{
		return MakeError(Sources.StealError());
	}

	TValueOrError<FTunerRecoilSearchResult, FString> Search = SearchStatForTarget(StatId, Spec);
	if (Search.HasError())
	{
		return MakeError(Search.StealError());
	}

	FTunerRecoilSuggestion Suggestion;
	Suggestion.Search = Search.StealValue();
	Suggestion.Markdown = LyraTunerRecoilSimImpl::FormatSearchMarkdown(Suggestion.Search, Spec);

	if (Suggestion.Search.bFound && !Suggestion.Search.bAlreadySatisfied)
	{
		const FString Summary = LyraTunerRecoilSimImpl::Summarize(Suggestion.Search, Spec);
		const FString FullReason = Reason.IsEmpty() ? Summary : FString::Printf(TEXT("%s\n%s"), *Reason, *Summary);
		TValueOrError<FTunerChangeProposal, FString> Proposal = LyraTuner::ProposeChange(StatId, Suggestion.Search.CandidateValue, FullReason, SourceIds);
		if (Proposal.HasError())
		{
			return MakeError(Proposal.StealError());
		}
		Suggestion.Proposal = Proposal.StealValue();
		Suggestion.bProposed = true;
		Suggestion.Markdown += TEXT("\n") + Suggestion.Proposal.Grounding;
	}

	UE_LOG(LogLyraTunerRecoil, Log, TEXT("SuggestRecoilForTarget%s\n%s"),
		Suggestion.bProposed ? *FString::Printf(TEXT(" (Proposal %s)"), *Suggestion.Proposal.Id.ToString()) : TEXT(""),
		*Suggestion.Markdown);
	return MakeValue(MoveTemp(Suggestion));
}

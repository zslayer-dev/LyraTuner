#include "TunerTargetSearch.h"

#include "TunerScalarSearch.h"
#include "TunerStatRegistry.h"

namespace LyraTunerTargetSearchImpl
{
	/** SpreadAtShot이면 그 탄까지는 쏘도록 탄 수를 늘린다. */
	FTunerFireScenario PrepareScenario(const FTunerTargetSpec& Spec)
	{
		FTunerFireScenario S = Spec.Scenario;
		if (Spec.Metric == ETunerSpreadMetric::SpreadAtShot)
		{
			S.ShotCount = FMath::Max(S.ShotCount, Spec.ShotIndex);
		}
		return S;
	}

	double DistanceToTarget(const FTunerMetricEval& Eval, const FTunerTargetSpec& Spec)
	{
		return LyraTuner::ScalarSearch::DistanceToGoal(Eval, Spec.Compare, Spec.Target, Spec.Tolerance);
	}
}

FTunerMetricEval LyraTuner::Search::EvaluateMetric(const FTunerSpreadSimResult& Result, const FTunerTargetSpec& Spec)
{
	FTunerMetricEval Eval;
	switch (Spec.Metric)
	{
	case ETunerSpreadMetric::SpreadAtShot:
		if (Result.Shots.IsValidIndex(Spec.ShotIndex - 1))
		{
			Eval.bValid = true;
			Eval.Value = Result.Shots[Spec.ShotIndex - 1].FinalSpreadAngle;
		}
		break;
	case ETunerSpreadMetric::MaxSpread:
		for (const FTunerShotSample& Shot : Result.Shots)
		{
			Eval.Value = Eval.bValid ? FMath::Max(Eval.Value, Shot.FinalSpreadAngle) : Shot.FinalSpreadAngle;
			Eval.bValid = true;
		}
		break;
	case ETunerSpreadMetric::RecoveryTime:
		if (Result.RecoveryTimeSecs >= 0.0)
		{
			Eval.bValid = true;
			Eval.Value = Result.RecoveryTimeSecs;
		}
		break;
	}
	Eval.bPass = LyraTunerTargetSearchImpl::DistanceToTarget(Eval, Spec) <= 0.0;
	return Eval;
}

TValueOrError<FTunerSearchResult, FString> LyraTuner::Search::SearchParam(
	const FTunerSpreadParams& Params, const FString& PropertyPath, double Min, double Max, const FTunerTargetSpec& Spec)
{
	using namespace LyraTuner::ScalarSearch;

	TValueOrError<double, FString> CurrentRead = LyraTuner::Spread::GetParam(Params, PropertyPath);
	if (CurrentRead.HasError())
	{
		return MakeError(CurrentRead.StealError());
	}
	if (!(Min < Max))
	{
		return MakeError(FString::Printf(TEXT("Invalid range [%g, %g]"), Min, Max));
	}
	if (Spec.Metric == ETunerSpreadMetric::SpreadAtShot && Spec.ShotIndex < 1)
	{
		return MakeError(FString::Printf(TEXT("ShotIndex must be >= 1 (got %d)"), Spec.ShotIndex));
	}

	const FTunerFireScenario Scenario = LyraTunerTargetSearchImpl::PrepareScenario(Spec);
	FTunerSearchResult Result;
	Result.CurrentValue = CurrentRead.GetValue();

	// 입력값 사본만 바꿔 시뮬레이션한다.
	auto Probe = [&](double Value) -> TProbe<FTunerSpreadSimResult>
	{
		FTunerSpreadParams Copy = Params;
		// 경로는 위 GetParam에서 확인했으므로 실패하지 않는다.
		(void)LyraTuner::Spread::SetParam(Copy, PropertyPath, Value);
		TProbe<FTunerSpreadSimResult> P;
		P.Value = Value;
		P.Sim = LyraTuner::Spread::Simulate(Copy, Scenario);
		P.Eval = EvaluateMetric(P.Sim, Spec);
		++Result.Evaluations;
		return P;
	};
	auto Distance = [&Spec](const FTunerMetricEval& Eval) { return LyraTunerTargetSearchImpl::DistanceToTarget(Eval, Spec); };

	TOutcome<FTunerSpreadSimResult> Out = Run<FTunerSpreadSimResult>(Result.CurrentValue, Min, Max, Probe, Distance);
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

TValueOrError<FTunerSearchResult, FString> LyraTuner::Search::SearchStatForTarget(FName StatId, const FTunerTargetSpec& Spec)
{
	const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
	if (!Desc)
	{
		return MakeError(FString::Printf(TEXT("Unknown stat: %s"), *StatId.ToString()));
	}

	const FName WeaponId = LyraTuner::Spread::FindWeaponForObjectPath(Desc->ObjectPath);
	if (WeaponId.IsNone())
	{
		return MakeError(FString::Printf(TEXT("Stat %s is not on a weapon the spread sim supports"), *StatId.ToString()));
	}

	TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(WeaponId);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}

	TValueOrError<FTunerSearchResult, FString> Result = SearchParam(Params.GetValue(), Desc->PropertyPath, Desc->Min, Desc->Max, Spec);
	if (Result.HasValue())
	{
		Result.GetValue().StatId = StatId;
	}
	return Result;
}

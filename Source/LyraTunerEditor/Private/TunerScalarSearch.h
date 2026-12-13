#pragma once

#include "CoreMinimal.h"
#include "TunerTargetSearch.h"

/**
 * 값 하나를 [Min, Max] 안에서 바꿔 목표를 만족하는 값을 찾는 공용 탐색(v0.2 격자·이분, v0.7 S3에서 분리).
 * 탄퍼짐(SearchParam)과 반동(SearchRecoilParam)이 같이 쓴다. 시뮬레이션 결과 타입(TSim)만 다르다.
 * 순수 계산이며 에셋을 건드리지 않는다.
 */
namespace LyraTuner::ScalarSearch
{
	/** 격자 점 수. 범위 0.3~1.0이면 간격 0.0175. */
	inline constexpr int32 GridPoints = 41;
	/** 이분 탐색 종료 폭. */
	inline constexpr double BisectWidth = 1.0e-4;
	inline constexpr int32 MaxBisectSteps = 30;
	/** 기획자에게 보여 줄 값의 단위. */
	inline constexpr double RoundStep = 0.01;

	/** 목표까지 남은 거리. 통과면 0 이하. 지표가 없으면 무한대. */
	inline double DistanceToGoal(const FTunerMetricEval& Eval, ETunerCompare Compare, double Target, double Tolerance)
	{
		if (!Eval.bValid)
		{
			return TNumericLimits<double>::Max();
		}
		switch (Compare)
		{
		case ETunerCompare::LessEqual:    return Eval.Value - (Target + Tolerance);
		case ETunerCompare::GreaterEqual: return (Target - Tolerance) - Eval.Value;
		case ETunerCompare::Approx:       return FMath::Abs(Eval.Value - Target) - Tolerance;
		}
		return TNumericLimits<double>::Max();
	}

	/** 한 값으로 시뮬레이션하고 평가한 결과. */
	template <typename TSim>
	struct TProbe
	{
		double Value = 0.0;
		FTunerMetricEval Eval;
		TSim Sim;
	};

	/** 탐색 결과. bFound가 false면 Chosen은 목표에 가장 가까운 값(참고용). */
	template <typename TSim>
	struct TOutcome
	{
		TProbe<TSim> Before;
		TProbe<TSim> Chosen;
		bool bFound = false;
		bool bAlreadySatisfied = false;
		FString Message;
	};

	/**
	 * 현재 값이 이미 통과면 그대로 → 격자(41점)로 훑고 → 통과 값 중 현재 값에 가장 가까운 것 →
	 * 현재 값(실패)과의 경계를 이분 탐색 → 0.01 단위로 통과 쪽 반올림해 다시 확인.
	 * Probe(값)은 호출마다 시뮬레이션 1회(호출 측이 횟수를 센다). Distance(평가)는 목표까지 거리(통과면 0 이하).
	 */
	template <typename TSim, typename ProbeFn, typename DistanceFn>
	TOutcome<TSim> Run(double Current, double Min, double Max, ProbeFn&& Probe, DistanceFn&& Distance)
	{
		TOutcome<TSim> Out;
		Out.Before = Probe(Current);

		if (Out.Before.Eval.bPass)
		{
			Out.bAlreadySatisfied = true;
			Out.bFound = true;
			Out.Chosen = Out.Before;
			Out.Message = TEXT("현재 값이 이미 목표를 만족한다. 바꿀 필요 없음.");
			return Out;
		}

		// 1) 격자로 훑는다.
		TArray<TProbe<TSim>> Grid;
		Grid.Reserve(GridPoints);
		for (int32 i = 0; i < GridPoints; ++i)
		{
			Grid.Add(Probe(Min + (Max - Min) * i / (GridPoints - 1)));
		}

		// 2) 통과하는 값 중 현재 값에 가장 가까운 것.
		const TProbe<TSim>* BestPass = nullptr;
		for (const TProbe<TSim>& P : Grid)
		{
			if (P.Eval.bPass && (!BestPass || FMath::Abs(P.Value - Current) < FMath::Abs(BestPass->Value - Current)))
			{
				BestPass = &P;
			}
		}

		if (!BestPass)
		{
			// 도달 불가: 목표에 가장 가까운 값을 참고용으로 돌려준다(같으면 현재 값에 가까운 쪽).
			const TProbe<TSim>* Closest = &Grid[0];
			for (const TProbe<TSim>& P : Grid)
			{
				const double D = Distance(P.Eval);
				const double BestD = Distance(Closest->Eval);
				if (D < BestD || (D == BestD && FMath::Abs(P.Value - Current) < FMath::Abs(Closest->Value - Current)))
				{
					Closest = &P;
				}
			}
			Out.Chosen = *Closest;
			Out.bFound = false;
			Out.Message = FString::Printf(
				TEXT("안전 범위 [%.2f, %.2f] 안에서는 목표에 도달할 수 없다. 가장 가까운 값 %.2f (지표 %.3f)."),
				Min, Max, Closest->Value, Closest->Eval.Value);
			return Out;
		}

		// 3) 통과 값과 현재 값(실패) 사이를 이분 탐색해 현재 값에 가장 가까운 통과 경계를 찾는다.
		TProbe<TSim> Pass = *BestPass;
		double FailValue = Current;
		for (int32 Step = 0; Step < MaxBisectSteps && FMath::Abs(Pass.Value - FailValue) > BisectWidth; ++Step)
		{
			TProbe<TSim> Mid = Probe((Pass.Value + FailValue) * 0.5);
			if (Mid.Eval.bPass)
			{
				Pass = MoveTemp(Mid);
			}
			else
			{
				FailValue = Mid.Value;
			}
		}

		// 4) 0.01 단위로, 통과 쪽(현재 값에서 멀어지는 방향)으로 반올림해 다시 확인한다.
		const double Scaled = Pass.Value / RoundStep;
		const double Rounded = FMath::Clamp(
			(Pass.Value > FailValue ? FMath::CeilToDouble(Scaled - 1.0e-9) : FMath::FloorToDouble(Scaled + 1.0e-9)) * RoundStep,
			Min, Max);
		TProbe<TSim> RoundedProbe = Probe(Rounded);
		Out.bFound = true;
		if (RoundedProbe.Eval.bPass)
		{
			Out.Chosen = MoveTemp(RoundedProbe);
			Out.Message = FString::Printf(TEXT("%.2f → %.2f 로 바꾸면 목표를 만족한다."), Current, Rounded);
		}
		else
		{
			Out.Chosen = MoveTemp(Pass);
			Out.Message = FString::Printf(
				TEXT("%.2f → %.4f 로 바꾸면 목표를 만족한다(0.01 단위 반올림 값 %.2f는 불만족)."), Current, Out.Chosen.Value, Rounded);
		}
		return Out;
	}
}

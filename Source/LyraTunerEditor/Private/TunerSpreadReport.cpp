#include "TunerSpreadReport.h"

#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

namespace
{
	bool IsAngleMetric(ETunerSpreadMetric Metric)
	{
		return Metric != ETunerSpreadMetric::RecoveryTime;
	}

	FString FormatValue(ETunerSpreadMetric Metric, double Value)
	{
		return IsAngleMetric(Metric) ? FString::Printf(TEXT("%.3f°"), Value) : FString::Printf(TEXT("%.2fs"), Value);
	}

	FString FormatEval(ETunerSpreadMetric Metric, const FTunerMetricEval& Eval)
	{
		return Eval.bValid ? FormatValue(Metric, Eval.Value) : FString(TEXT("없음"));
	}

	FString PassMark(const FTunerMetricEval& Eval)
	{
		return Eval.bPass ? TEXT("통과") : TEXT("불통과");
	}

	FString MetricName(const FTunerTargetSpec& Spec)
	{
		switch (Spec.Metric)
		{
		case ETunerSpreadMetric::SpreadAtShot: return FString::Printf(TEXT("%d발째 퍼짐"), Spec.ShotIndex);
		case ETunerSpreadMetric::MaxSpread:    return TEXT("최대 퍼짐");
		case ETunerSpreadMetric::RecoveryTime: return TEXT("회복 시간");
		}
		return TEXT("?");
	}

	/** 목표 칸. 예: "≤ 2.500°", "≈ 2.800° ± 0.050°". */
	FString TargetCell(const FTunerTargetSpec& Spec)
	{
		const TCHAR* Op = Spec.Compare == ETunerCompare::LessEqual ? TEXT("≤")
			: Spec.Compare == ETunerCompare::GreaterEqual ? TEXT("≥") : TEXT("≈");
		FString Cell = FString::Printf(TEXT("%s %s"), Op, *FormatValue(Spec.Metric, Spec.Target));
		if (Spec.Tolerance > 0.0)
		{
			Cell += FString::Printf(TEXT(" ± %s"), *FormatValue(Spec.Metric, Spec.Tolerance));
		}
		return Cell;
	}

	void AppendRecoveryAndInterval(FString& Out, const FTunerFireScenario& Scenario, const FTunerSpreadSimResult& Sim)
	{
		Out += Sim.RecoveryTimeSecs >= 0.0
			? FString::Printf(TEXT("- 회복 시간(마지막 발 → 최소 퍼짐): %.2fs\n"), Sim.RecoveryTimeSecs)
			: FString::Printf(TEXT("- 회복 시간: 마지막 발 이후 %.1fs 안에 최소 퍼짐으로 돌아오지 않음\n"), Scenario.PostFireSimSecs);
		Out += FString::Printf(TEXT("- 발사 간격: %.3fs, 틱 양자화 후 실효 %.4fs\n"), Sim.FireIntervalSecs, Sim.EffectiveFireIntervalSecs);
	}

	void AppendAssumptions(FString& Out, const FTunerSpreadSimResult& Sim)
	{
		Out += TEXT("\n가정 (라이플·권총 정지 사격은 PIE와 발별 일치 확인, 12-04. 결과는 StartPIEVerification으로 재확인 가능)\n");
		for (const FString& A : Sim.Assumptions)
		{
			Out += FString::Printf(TEXT("- %s\n"), *A);
		}
	}
}

FString LyraTuner::Report::DescribeScenario(const FTunerFireScenario& S)
{
	TArray<FString> Pose;
	Pose.Add(S.bAiming ? TEXT("조준") : TEXT("비조준"));
	Pose.Add(S.bStandingStill ? TEXT("정지") : TEXT("이동"));
	if (S.bCrouching)
	{
		Pose.Add(TEXT("앉기"));
	}
	if (S.bJumpingOrFalling)
	{
		Pose.Add(TEXT("점프·낙하"));
	}
	return FString::Printf(TEXT("%d발, %s, 시작 heat %s"), S.ShotCount, *FString::Join(Pose, TEXT("·")),
		S.StartHeat == ETunerSpreadStartHeat::Cold ? TEXT("Cold(최소)") : TEXT("Equip(중간)"));
}

FString LyraTuner::Report::DescribeTarget(const FTunerTargetSpec& Spec)
{
	return FString::Printf(TEXT("%s %s"), *MetricName(Spec), *TargetCell(Spec));
}

FString LyraTuner::Report::FormatSimMarkdown(FName WeaponId, const FTunerFireScenario& Scenario, const FTunerSpreadSimResult& Sim)
{
	FString Out = FString::Printf(TEXT("### %s 탄퍼짐 시뮬레이션\n사격 조건: %s\n\n"), *WeaponId.ToString(), *DescribeScenario(Scenario));
	Out += TEXT("| 발 | 시각(s) | heat | 기본 각도 | 배율 | 최종 각도 |\n|---:|---:|---:|---:|---:|---:|\n");
	for (const FTunerShotSample& Shot : Sim.Shots)
	{
		Out += FString::Printf(TEXT("| %d | %.3f | %.2f | %.3f° | %s | %.3f° |\n"),
			Shot.ShotIndex, Shot.TimeSecs, Shot.Heat, Shot.BaseSpreadAngle,
			*(Shot.bFirstShotAccuracy ? FString(TEXT("첫 발 정확도")) : FString::Printf(TEXT("%.3f"), Shot.Multiplier)),
			Shot.FinalSpreadAngle);
	}
	Out += TEXT("\n");
	AppendRecoveryAndInterval(Out, Scenario, Sim);
	AppendAssumptions(Out, Sim);
	return Out;
}

FString LyraTuner::Report::SummarizeSearch(const FTunerSearchResult& R, const FTunerTargetSpec& Spec)
{
	return FString::Printf(TEXT("%s %s → %s (목표 %s, 시뮬레이터 기준)"),
		*MetricName(Spec), *FormatEval(Spec.Metric, R.Before), *FormatEval(Spec.Metric, R.After), *TargetCell(Spec));
}

FString LyraTuner::Report::FormatSearchMarkdown(const FTunerSearchResult& R, const FTunerTargetSpec& Spec)
{
	const TCHAR* Outcome = R.bAlreadySatisfied ? TEXT("이미 충족") : R.bFound ? TEXT("제안") : TEXT("도달 불가");
	FString Out = FString::Printf(TEXT("### %s: %.2f → %.2f (%s)\n"), *R.StatId.ToString(), R.CurrentValue, R.CandidateValue, Outcome);
	Out += FString::Printf(TEXT("목표: %s / 사격 조건: %s\n%s\n"), *DescribeTarget(Spec), *DescribeScenario(Spec.Scenario), *R.Message);
	if (const FTunerStatDesc* Desc = FTunerStatRegistry::Find(R.StatId))
	{
		Out += FString::Printf(TEXT("적용 후 조치: %s\n"), *LyraTuner::DescribePostApply(Desc->PostApply));
	}
	Out += TEXT("\n");

	Out += TEXT("| 지표 | 변경 전 | 변경 후 | 목표 | 통과(전 → 후) |\n|---|---:|---:|---:|---|\n");
	Out += FString::Printf(TEXT("| %s | %s | %s | %s | %s → %s |\n\n"), *MetricName(Spec),
		*FormatEval(Spec.Metric, R.Before), *FormatEval(Spec.Metric, R.After), *TargetCell(Spec), *PassMark(R.Before), *PassMark(R.After));

	Out += TEXT("| 발 | 변경 전 | 변경 후 |\n|---:|---:|---:|\n");
	const int32 Rows = FMath::Max(R.BeforeSim.Shots.Num(), R.AfterSim.Shots.Num());
	for (int32 i = 0; i < Rows; ++i)
	{
		auto Cell = [i](const FTunerSpreadSimResult& Sim) -> FString
		{
			if (!Sim.Shots.IsValidIndex(i))
			{
				return TEXT("-");
			}
			const FTunerShotSample& Shot = Sim.Shots[i];
			return Shot.bFirstShotAccuracy ? FString::Printf(TEXT("%.3f° (첫 발)"), Shot.FinalSpreadAngle)
				: FString::Printf(TEXT("%.3f°"), Shot.FinalSpreadAngle);
		};
		// 목표 대상 탄은 굵게 표시한다.
		const bool bTargetRow = Spec.Metric == ETunerSpreadMetric::SpreadAtShot && i + 1 == Spec.ShotIndex;
		Out += bTargetRow
			? FString::Printf(TEXT("| **%d** | **%s** | **%s** |\n"), i + 1, *Cell(R.BeforeSim), *Cell(R.AfterSim))
			: FString::Printf(TEXT("| %d | %s | %s |\n"), i + 1, *Cell(R.BeforeSim), *Cell(R.AfterSim));
	}

	auto Recovery = [](const FTunerSpreadSimResult& Sim) -> FString
	{
		return Sim.RecoveryTimeSecs >= 0.0 ? FString::Printf(TEXT("%.2fs"), Sim.RecoveryTimeSecs) : FString(TEXT("회복 안 됨"));
	};
	Out += FString::Printf(TEXT("\n- 회복 시간: 변경 전 %s, 변경 후 %s\n"), *Recovery(R.BeforeSim), *Recovery(R.AfterSim));
	Out += FString::Printf(TEXT("- 발사 간격: %.3fs, 틱 양자화 후 실효 %.4fs\n- 시뮬레이션 %d회\n"),
		R.AfterSim.FireIntervalSecs, R.AfterSim.EffectiveFireIntervalSecs, R.Evaluations);
	AppendAssumptions(Out, R.AfterSim);
	return Out;
}

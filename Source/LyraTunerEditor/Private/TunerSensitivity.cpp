#include "TunerSensitivity.h"

#include "TunerSpreadReport.h"
#include "TunerStatRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerSensitivity)

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerSensitivity, Log, All);

// unity 빌드에서 다른 cpp의 익명 네임스페이스 이름과 겹치지 않도록 이름 있는 네임스페이스를 쓴다.
namespace TunerSensitivityDetail
{
	/** 시뮬이 다루지만 레지스트리 스탯이 아닐 수 있는 입력값. */
	const TCHAR* const ExtraPaths[] =
	{
		TEXT("SpreadAngleMultiplier_Aiming"),
		TEXT("SpreadAngleMultiplier_StandingStill"),
		TEXT("SpreadAngleMultiplier_Crouching"),
		TEXT("SpreadAngleMultiplier_JumpingOrFalling"),
		TEXT("SpreadRecoveryCooldownDelay"),
		TEXT("HeatToCoolDownPerSecondCurve.EditorCurveData.Keys[0].Value"),
		TEXT("HeatToHeatPerShotCurve.EditorCurveData.Keys[0].Value"),
		TEXT("HeatToSpreadCurve.EditorCurveData.Keys[0].Value"),
	};

	FTunerFireScenario PrepareScenario(const FTunerTargetSpec& Spec, ETunerSpreadRecoveryMode Mode)
	{
		FTunerFireScenario S = Spec.Scenario;
		if (Spec.Metric == ETunerSpreadMetric::SpreadAtShot)
		{
			S.ShotCount = FMath::Max(S.ShotCount, Spec.ShotIndex);
		}
		S.RecoveryMode = Mode;
		return S;
	}

	/** 기준이 0에 가까우면 절대 변화를 그대로 쓴다. */
	double ChangePct(double Value, double Base)
	{
		const double Denom = FMath::Abs(Base) > 1.0e-9 ? FMath::Abs(Base) : 1.0;
		return (Value - Base) / Denom * 100.0;
	}

	bool IsNoChange(double Pct)
	{
		return FMath::Abs(Pct) < 1.0e-4;
	}

	FString FormatMetric(ETunerSpreadMetric Metric, double Value)
	{
		return Metric == ETunerSpreadMetric::RecoveryTime ? FString::Printf(TEXT("%.3fs"), Value) : FString::Printf(TEXT("%.3f°"), Value);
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

	const TCHAR* VerdictText(ETunerSensitivityVerdict V)
	{
		switch (V)
		{
		case ETunerSensitivityVerdict::Effective:          return TEXT("영향 있음");
		case ETunerSensitivityVerdict::NoEffectInScenario: return TEXT("이 조건에선 무관");
		case ETunerSensitivityVerdict::SuspectBug:         return TEXT("**버그 의심**(실제 0, 수정 모드에선 영향)");
		case ETunerSensitivityVerdict::NoMetric:           return TEXT("지표 없음");
		}
		return TEXT("?");
	}

	FString FormatMarkdown(const FTunerSensitivityReport& R, const FTunerTargetSpec& Spec)
	{
		using namespace TunerSensitivityDetail;
		const int32 Pct = FMath::RoundToInt(R.Fraction * 100.0);
		FString Out = FString::Printf(TEXT("### %s 민감도 (입력값 ±%d%%)\n지표: %s / 사격 조건: %s\n\n"),
			*R.WeaponId.ToString(), Pct, *MetricName(Spec), *LyraTuner::Report::DescribeScenario(Spec.Scenario));
		Out += FString::Printf(TEXT("| 입력값 | 현재 | -%d%% | 기준 | +%d%% | 변화(-/+) | 수정 모드 변화 | 판정 |\n"), Pct, Pct);
		Out += TEXT("|---|---:|---:|---:|---:|---:|---:|---|\n");
		for (const FTunerSensitivityRow& Row : R.Rows)
		{
			if (Row.Verdict == ETunerSensitivityVerdict::NoMetric)
			{
				Out += FString::Printf(TEXT("| %s | %.3f | - | - | - | - | - | %s |\n"), *Row.Label, Row.CurrentValue, VerdictText(Row.Verdict));
				continue;
			}
			const FString FixedCell = Row.bFixedModeValid ? FString::Printf(TEXT("%.1f%%"), Row.FixedModeMaxChangePct) : FString(TEXT("- (지표 없음)"));
			Out += FString::Printf(TEXT("| %s | %.3f | %s | %s | %s | %+.1f%% / %+.1f%% | %s | %s |\n"),
				*Row.Label, Row.CurrentValue,
				*FormatMetric(Spec.Metric, Row.MetricMinus), *FormatMetric(Spec.Metric, Row.MetricBase), *FormatMetric(Spec.Metric, Row.MetricPlus),
				Row.ChangeMinusPct, Row.ChangePlusPct, *FixedCell, VerdictText(Row.Verdict));
		}
		if (!R.Skipped.IsEmpty())
		{
			Out += TEXT("\n건너뜀\n");
			for (const FString& S : R.Skipped)
			{
				Out += FString::Printf(TEXT("- %s\n"), *S);
			}
		}
		Out += TEXT("\n- 변화(-/+)는 실제 Lyra 동작(LastFireTime 미갱신, 매 틱 회복) 기준. 수정 모드는 마지막 발 이후 delay가 지나야 회복하는 비교용 모드.\n");
		Out += TEXT("- 입력값 하나씩만 바꾼 결과(동시 변경 없음). 시뮬레이터 가정은 SimulateSpread 리포트와 같다(정지 사격 PIE 일치 확인).\n");
		return Out;
	}
}

TValueOrError<FTunerSensitivityReport, FString> LyraTuner::Sensitivity::AnalyzeParams(
	const FTunerSpreadParams& Params, const TArray<TPair<FString, FString>>& LabeledPaths,
	const FTunerTargetSpec& Spec, double Fraction)
{
	using namespace TunerSensitivityDetail;
	if (!(Fraction > 0.0 && Fraction < 1.0))
	{
		return MakeError(FString::Printf(TEXT("Fraction must be in (0, 1) (got %g)"), Fraction));
	}
	if (Spec.Metric == ETunerSpreadMetric::SpreadAtShot && Spec.ShotIndex < 1)
	{
		return MakeError(FString::Printf(TEXT("ShotIndex must be >= 1 (got %d)"), Spec.ShotIndex));
	}

	const FTunerFireScenario Actual = PrepareScenario(Spec, ETunerSpreadRecoveryMode::LyraActual);
	const FTunerFireScenario Fixed = PrepareScenario(Spec, ETunerSpreadRecoveryMode::FixedLastFireTime);

	FTunerSensitivityReport Report;
	Report.WeaponId = Params.WeaponId;
	Report.Fraction = Fraction;

	for (const TPair<FString, FString>& Item : LabeledPaths)
	{
		TValueOrError<double, FString> Current = LyraTuner::Spread::GetParam(Params, Item.Value);
		if (Current.HasError())
		{
			Report.Skipped.Add(FString::Printf(TEXT("%s: %s"), *Item.Key, *Current.GetError()));
			continue;
		}

		// 값을 바꿔 시뮬레이션하고 지표를 뽑는다. 지표가 없으면 unset.
		auto Measure = [&](double Value, const FTunerFireScenario& Scenario) -> TOptional<double>
		{
			FTunerSpreadParams Copy = Params;
			(void)LyraTuner::Spread::SetParam(Copy, Item.Value, Value);
			const FTunerMetricEval Eval = LyraTuner::Search::EvaluateMetric(LyraTuner::Spread::Simulate(Copy, Scenario), Spec);
			return Eval.bValid ? TOptional<double>(Eval.Value) : TOptional<double>();
		};

		const double V0 = Current.GetValue();
		const double VMinus = V0 * (1.0 - Fraction);
		const double VPlus = V0 * (1.0 + Fraction);

		FTunerSensitivityRow Row;
		Row.Label = Item.Key;
		Row.PropertyPath = Item.Value;
		Row.CurrentValue = V0;

		const TOptional<double> A0 = Measure(V0, Actual), AMinus = Measure(VMinus, Actual), APlus = Measure(VPlus, Actual);
		const TOptional<double> F0 = Measure(V0, Fixed), FMinus = Measure(VMinus, Fixed), FPlus = Measure(VPlus, Fixed);
		if (!A0 || !AMinus || !APlus)
		{
			Row.Verdict = ETunerSensitivityVerdict::NoMetric;
			Report.Rows.Add(Row);
			continue;
		}

		Row.MetricBase = *A0;
		Row.MetricMinus = *AMinus;
		Row.MetricPlus = *APlus;
		Row.ChangeMinusPct = ChangePct(*AMinus, *A0);
		Row.ChangePlusPct = ChangePct(*APlus, *A0);
		const bool bFixedValid = F0 && FMinus && FPlus;
		Row.bFixedModeValid = bFixedValid;
		Row.FixedModeMaxChangePct = bFixedValid
			? FMath::Max(FMath::Abs(ChangePct(*FMinus, *F0)), FMath::Abs(ChangePct(*FPlus, *F0)))
			: 0.0;

		const bool bActualFlat = IsNoChange(Row.ChangeMinusPct) && IsNoChange(Row.ChangePlusPct);
		const bool bFixedFlat = !bFixedValid || IsNoChange(Row.FixedModeMaxChangePct);
		Row.Verdict = !bActualFlat ? ETunerSensitivityVerdict::Effective
			: bFixedFlat ? ETunerSensitivityVerdict::NoEffectInScenario
			: ETunerSensitivityVerdict::SuspectBug;
		Report.Rows.Add(Row);
	}

	// 실제 동작 변화가 큰 순서. 지표 없음은 맨 뒤.
	Report.Rows.StableSort([](const FTunerSensitivityRow& A, const FTunerSensitivityRow& B)
	{
		const bool bAValid = A.Verdict != ETunerSensitivityVerdict::NoMetric;
		const bool bBValid = B.Verdict != ETunerSensitivityVerdict::NoMetric;
		if (bAValid != bBValid)
		{
			return bAValid;
		}
		return FMath::Max(FMath::Abs(A.ChangeMinusPct), FMath::Abs(A.ChangePlusPct))
			> FMath::Max(FMath::Abs(B.ChangeMinusPct), FMath::Abs(B.ChangePlusPct));
	});

	Report.Markdown = FormatMarkdown(Report, Spec);
	return MakeValue(MoveTemp(Report));
}

TValueOrError<FTunerSensitivityReport, FString> LyraTuner::Sensitivity::AnalyzeWeapon(
	FName WeaponId, const FTunerTargetSpec& Spec, double Fraction)
{
	TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(WeaponId);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}

	// 레지스트리 스탯을 먼저(StatId로 표시), 그다음 시뮬이 다루는 나머지 입력값(프로퍼티 이름으로 표시).
	TArray<TPair<FString, FString>> LabeledPaths;
	for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
	{
		if (LyraTuner::Spread::FindWeaponForObjectPath(Desc.ObjectPath) == WeaponId)
		{
			LabeledPaths.Emplace(Desc.StatId.ToString(), Desc.PropertyPath);
		}
	}
	for (const TCHAR* Path : TunerSensitivityDetail::ExtraPaths)
	{
		if (!LabeledPaths.ContainsByPredicate([Path](const TPair<FString, FString>& P) { return P.Value == Path; }))
		{
			FString Label(Path);
			Label.RemoveFromEnd(TEXT(".EditorCurveData.Keys[0].Value"));
			LabeledPaths.Emplace(Label, Path);
		}
	}

	TValueOrError<FTunerSensitivityReport, FString> Report = AnalyzeParams(Params.GetValue(), LabeledPaths, Spec, Fraction);
	if (Report.HasValue())
	{
		Report.GetValue().WeaponId = WeaponId;
		UE_LOG(LogLyraTunerSensitivity, Log, TEXT("AnalyzeSensitivity\n%s"), *Report.GetValue().Markdown);
	}
	return Report;
}

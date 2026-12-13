#pragma once

#include "CoreMinimal.h"
#include "TunerTargetSearch.h"
#include "TunerSensitivity.generated.h"

/** 입력값 하나의 민감도 판정. */
UENUM(BlueprintType)
enum class ETunerSensitivityVerdict : uint8
{
	/** 실제 Lyra 동작에서 지표가 움직인다. */
	Effective,
	/** 두 회복 모드 모두에서 지표가 그대로다. 이 사격 조건에서는 쓰이지 않는 값(예: 앉지 않을 때 앉기 배율). */
	NoEffectInScenario,
	/** 실제 Lyra 동작에서는 그대로인데 수정 모드(마지막 발 기준 회복)에서는 움직인다. LastFireTime 미갱신 버그 의심. */
	SuspectBug,
	/** 지표를 계산할 수 없다(예: 시뮬 시간 안에 회복 안 됨). */
	NoMetric,
};

/** 입력값 하나를 ±Fraction 바꿨을 때의 지표. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSensitivityRow
{
	GENERATED_BODY()

	/** 레지스트리 스탯이면 StatId, 아니면 프로퍼티 이름. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Label;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString PropertyPath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CurrentValue = 0.0;

	/** 실제 Lyra 동작(LyraActual)에서의 지표: -Fraction, 현재, +Fraction. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MetricMinus = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MetricBase = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MetricPlus = 0.0;

	/** 실제 동작 지표 변화율(%). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ChangeMinusPct = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ChangePlusPct = 0.0;

	/** 수정 모드(FixedLastFireTime)에서 ±Fraction 중 큰 쪽 변화율 절댓값(%). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FixedModeMaxChangePct = 0.0;

	/** 수정 모드에서 세 값 모두 지표를 계산할 수 있었는지. false면 FixedModeMaxChangePct는 의미 없음. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFixedModeValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerSensitivityVerdict Verdict = ETunerSensitivityVerdict::Effective;
};

/** 무기 하나의 민감도 리포트. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSensitivityReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Fraction = 0.1;

	/** 실제 동작 변화가 큰 순서. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerSensitivityRow> Rows;

	/** 건너뛴 입력값과 이유(예: 키가 여러 개인 커브). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Skipped;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

namespace LyraTuner::Sensitivity
{
	/**
	 * 입력값 사본의 각 경로를 ±Fraction 바꿔 시뮬레이션하고 지표 변화를 잰다. 순수 계산.
	 * Spec의 지표·사격 조건만 쓰고 목표값은 쓰지 않는다. 회복 모드는 실제/수정 둘 다 계산한다.
	 * @param LabeledPaths (표시 이름, PropertyPath) 목록.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerSensitivityReport, FString> AnalyzeParams(
		const FTunerSpreadParams& Params, const TArray<TPair<FString, FString>>& LabeledPaths,
		const FTunerTargetSpec& Spec, double Fraction);

	/** 무기의 레지스트리 스탯 + 시뮬이 다루는 나머지 입력값(delay, 앉기·점프 배율, 상수 커브)을 분석한다. 에셋은 읽기만. */
	LYRATUNEREDITOR_API TValueOrError<FTunerSensitivityReport, FString> AnalyzeWeapon(
		FName WeaponId, const FTunerTargetSpec& Spec, double Fraction = 0.1);
}

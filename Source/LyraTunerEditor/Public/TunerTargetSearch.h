#pragma once

#include "CoreMinimal.h"
#include "TunerSpreadSim.h"
#include "TunerTargetSearch.generated.h"

/** 시뮬레이션 결과에서 뽑는 지표. */
UENUM(BlueprintType)
enum class ETunerSpreadMetric : uint8
{
	/** ShotIndex번째 탄의 최종 퍼짐 각도(도). */
	SpreadAtShot,
	/** 사격한 모든 탄 중 최대 최종 퍼짐 각도(도). */
	MaxSpread,
	/** 마지막 발 이후 최소 퍼짐으로 돌아오기까지 걸린 시간(초). 못 돌아오면 지표 없음. */
	RecoveryTime,
};

/** 목표와 비교하는 방법. */
UENUM(BlueprintType)
enum class ETunerCompare : uint8
{
	/** 지표 ≤ 목표 + 허용오차. */
	LessEqual,
	/** 지표 ≥ 목표 - 허용오차. */
	GreaterEqual,
	/** |지표 - 목표| ≤ 허용오차. */
	Approx,
};

/** 목표 스펙: "어떤 사격 조건에서 어떤 지표가 목표값을 만족해야 하는가". */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerTargetSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerSpreadMetric Metric = ETunerSpreadMetric::SpreadAtShot;

	/** SpreadAtShot에서 몇 번째 탄인지(1부터). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 ShotIndex = 10;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FTunerFireScenario Scenario;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerCompare Compare = ETunerCompare::LessEqual;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double Target = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double Tolerance = 0.0;
};

/** 지표 하나를 평가한 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerMetricEval
{
	GENERATED_BODY()

	/** 지표를 계산할 수 있었는지(예: 탄 수 부족, 회복 안 됨이면 false). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Value = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;
};

/** 스탯 하나를 바꿔 목표를 맞추는 탐색 결과. 에셋은 바꾸지 않는다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSearchResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName StatId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CurrentValue = 0.0;

	/** 제안 값. bFound가 false면 목표에 가장 가까운 값(참고용). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CandidateValue = 0.0;

	/** 목표를 만족하는 값을 찾았는지(이미 충족 포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFound = false;

	/** 현재 값이 이미 목표를 만족해 바꿀 필요가 없는지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bAlreadySatisfied = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerMetricEval Before;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerMetricEval After;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerSpreadSimResult BeforeSim;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerSpreadSimResult AfterSim;

	/** 시뮬레이션 횟수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Evaluations = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Message;
};

namespace LyraTuner::Search
{
	/** 결과에서 지표를 뽑아 목표와 비교한다. */
	LYRATUNEREDITOR_API FTunerMetricEval EvaluateMetric(const FTunerSpreadSimResult& Result, const FTunerTargetSpec& Spec);

	/**
	 * 입력값 사본의 한 필드(PropertyPath)를 [Min, Max] 안에서 바꿔 목표를 만족하는 값을 찾는다.
	 * 격자(41점)로 훑고 → 통과 값 중 현재 값에 가장 가까운 것 → 이웃 실패 값과의 경계를 이분 탐색 → 0.01 단위로 반올림.
	 * 순수 계산이며 에셋을 건드리지 않는다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerSearchResult, FString> SearchParam(
		const FTunerSpreadParams& Params, const FString& PropertyPath, double Min, double Max, const FTunerTargetSpec& Spec);

	/** 레지스트리 스탯으로 탐색한다: 무기 값을 읽고(에셋 읽기만) SearchParam을 부른다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerSearchResult, FString> SearchStatForTarget(FName StatId, const FTunerTargetSpec& Spec);
}

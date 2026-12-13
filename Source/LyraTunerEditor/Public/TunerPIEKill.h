#pragma once

#include "CoreMinimal.h"
#include "TunerDamageModel.h"
#include "TunerPIELog.h"

#include "TunerPIEKill.generated.h"

/** 연사 1회의 처치 실측과 GetShotsToKill 예측 비교. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEKillVolley
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Volley = 1;

	/** 이 연사에서 기록된 사격 수(처치 후 멈춤). 명중 수와 차이 = 빗나감. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotsFired = 0;

	/** 표적 체력이 줄어든 명중 수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 HitCount = 0;

	/** 체력이 0이 된 명중까지의 명중 수. 처치 못 하면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 HitsToKill = -1;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bKilled = false;

	/** 첫 명중 직전 체력(실측). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double StartHealth = 0.0;

	/** 실측 최대 체력. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxHealth = 0.0;

	/** 첫 명중의 체력 감소량(실측 1회 데미지). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredDamage = 0.0;

	/** 연사가 끝날 때 에셋 값으로 계산한 예측. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedDamage = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 PredictedShotsToKill = -1;

	/** 예측에 쓴 대상 체력(전제). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double AssumedHealth = 0.0;

	/** 감소량이 예측(마지막은 min(데미지, 남은 체력))과 다른 명중 수. 약점(머리) 명중 등. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 UnexpectedHits = 0;

	/** 처치했고, 명중 수·1회 데미지·최대 체력이 예측·전제와 같고, 예상 밖 명중이 없음. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;

	/** 한 줄 판정(실패 이유 포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Verdict;
};

namespace LyraTuner::PIE
{
	/**
	 * 기록된 체력 감소에서 연사 Volley(1부터)를 골라 예측과 비교한다. 순수 계산.
	 * @param Predicted 연사 끝 시점 에셋 값의 GetShotsToKill 결과.
	 * @param AssumedHealth 예측 전제의 대상 체력(실측 최대 체력과 비교).
	 */
	LYRATUNEREDITOR_API FTunerPIEKillVolley EvaluateKillVolley(const TArray<FTunerPIEDamageHit>& Hits, int32 Volley, int32 ShotsFired,
		const FTunerKillResult& Predicted, double AssumedHealth);

	/** 연사별 비교 표(마크다운). */
	LYRATUNEREDITOR_API FString FormatKillMarkdown(const TArray<FTunerPIEKillVolley>& Volleys);
}

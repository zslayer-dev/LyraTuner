#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"
#include "Templates/ValueOrError.h"
#include "TunerChangeProposal.h"
#include "TunerDamageModel.generated.h"

/** 처치 발 수 계산의 전제. 리포트에 그대로 표시한다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerKillScenario
{
	GENERATED_BODY()

	/** 대상 체력. Lyra ULyraHealthSet 기본 100(PIE 미검증). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double TargetHealth = 100.0;

	/** 발사 원점 → 명중점 거리(m). 감쇠 커브는 cm로 평가한다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double DistanceMeters = 20.0;

	/** 약점(Gameplay.Zone.WeakSpot 재질) 명중인지. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bWeakSpot = false;
};

/** 무기 하나의 데미지 입력값. 에셋에서 읽은 사본. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerDamageParams
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	/** 데미지 GE의 BaseDamage(한 발). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BaseDamage = 0.0;

	/** 무기 인스턴스 DistanceDamageFalloff. 거리(cm) → 배율. 키가 없으면 1. */
	UPROPERTY()
	FRichCurve DistanceFalloff;

	/** 무기 인스턴스 MaterialDamageMultiplier의 Gameplay.Zone.WeakSpot 값. 없으면 1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double WeakSpotMultiplier = 1.0;
};

/** 처치 발 수 계산 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerKillResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double DistanceAttenuation = 1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaterialMultiplier = 1.0;

	/** 한 발 데미지 = BaseDamage × 거리 감쇠 × 재질 배율. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double DamagePerShot = 0.0;

	/** 처치에 필요한 발 수(모두 명중 가정). 데미지가 0이면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotsToKill = -1;
};

/** GetShotsToKill 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerKillReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerDamageParams Params;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerKillScenario Scenario;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerKillResult Result;

	/** 전제 결과와 거리·부위별 처치 발 수 표(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 목표 처치 발 수 → 데미지 후보 → 변경안. 에셋은 바꾸지 않는다(적용은 ApplyChange 승인 뒤). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerDamageSuggestion
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName StatId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerKillScenario Scenario;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 TargetShots = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CurrentDamage = 0.0;

	/** 제안 데미지. bFound가 false면 범위 안에서 목표에 가장 가까운 값(참고용). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CandidateDamage = 0.0;

	/** 목표 발 수를 만드는 값을 안전 범위 안에서 찾았는지(이미 충족 포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFound = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bAlreadySatisfied = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerKillResult Before;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerKillResult After;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Message;

	/** 전제·변경 전후·거리·부위 표(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;

	/** 변경안을 만들었는지. 이미 충족·도달 불가면 false. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bProposed = false;

	/** bProposed일 때만 유효. ApplyChange에 Proposal.Id를 넘긴다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerChangeProposal Proposal;
};

namespace LyraTuner::Damage
{
	/** 무기 Id의 데미지 스탯 Id. 예: "Rifle" → "Rifle.Damage". 레지스트리에 없으면 NAME_None. */
	LYRATUNEREDITOR_API FName GetDamageStatId(FName WeaponId);

	/** 데미지(레지스트리 스탯)·거리 감쇠 커브·약점 배율을 읽는다. 에셋은 바꾸지 않는다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerDamageParams, FString> ReadDamageParams(FName WeaponId);

	/** Lyra LyraDamageExecution·LyraHealthSet과 같은 float 계산으로 처치 발 수를 센다. 순수 계산. */
	LYRATUNEREDITOR_API FTunerKillResult ComputeShotsToKill(const FTunerDamageParams& Params, const FTunerKillScenario& Scenario);

	/** 전제 결과와 거리·부위별 표. Output Log에도 남긴다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerKillReport, FString> GetShotsToKill(FName WeaponId, const FTunerKillScenario& Scenario);

	/**
	 * 전제에서 처치 발 수가 정확히 TargetShots가 되는 데미지 중 현재 값에 가장 가까운 값(0.01 단위)을 찾고,
	 * 안전 범위 안이면 변경안(Proposed)을 만든다. 올리기·내리기 모두 된다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerDamageSuggestion, FString> SuggestDamageForShotsToKill(
		FName StatId, const FTunerKillScenario& Scenario, int32 TargetShots, const FString& Reason,
		const TArray<FString>& SourceIds = TArray<FString>());
}

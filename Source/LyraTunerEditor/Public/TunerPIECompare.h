#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerPIELog.h"

#include "TunerPIECompare.generated.h"

/** 사격 1발의 예측(시뮬) vs 실측(PIE). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIECompareRow
{
	GENERATED_BODY()

	/** 1부터. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotIndex = 0;

	/** 첫 발 기준 시각(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredHeat = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedHeat = 0.0;

	/** 배율 적용 전 각도(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredAngle = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedAngle = 0.0;

	/** 실측 최종 각도 = Debug 각도 × Debug 배율. 첫 발 정확도(배율 0)는 반영되지 않는다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredFinal = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedFinal = 0.0;

	/** 최종 각도를 비교했는지. 첫 발은 실측에 첫 발 정확도가 없어 제외한다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFinalCompared = true;

	/** 시뮬이 이 발을 첫 발 정확도(배율 0)로 판정했는지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPredictedFirstShotAccuracy = false;
};

/** 시뮬레이터 예측과 PIE 실측의 비교 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIECompareReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIECompareRow> Rows;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxHeatError = 0.0;

	/** 비교한 발(첫 발 제외)의 최종 각도 최대 오차(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxFinalError = 0.0;

	/** 허용 오차(heat 1e-3, 각도 0.01°) 안이면 true. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;

	/**
	 * 틱 순서 판정: 첫 발 프레임 끝의 heat. 사격 간격이 같으면 두 순서 모두 사격 직전 heat가 같아서,
	 * 최소 heat 클램프가 걸리는 첫 발 프레임에서만 순서가 드러난다. 실측 프레임이 없으면 -1.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredFirstFrameHeat = -1.0;

	/** 발사 → 무기 Tick 순서일 때의 예측. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireFirstFrameHeat = 0.0;

	/** 무기 Tick → 발사 순서일 때의 예측. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TickFirstFrameHeat = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredMultiplier = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedMultiplier = 0.0;

	/** 실측 평균 연사 간격(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredInterval = 0.0;

	/** 시뮬 기본 모델(간격 모드)의 실효 연사 간격(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedInterval = 0.0;

	/** 마지막 발 후 회복(초). 실측이 없으면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredRecovery = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedRecovery = -1.0;

	/** 가정별 판정 문장. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Verdicts;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/**
 * delay 버그 재현 결과: 회복 지연(SpreadRecoveryCooldownDelay)만 바꾼 두 PIE 실행의 비교.
 * Lyra는 LastFireTime을 갱신하지 않아 delay가 무시된다(내부 조사 노트 "회복 및 Lyra 원본 버그").
 */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEDelayCheckReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	/** 에셋 값(기준 실행). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BaseDelaySecs = 0.0;

	/** PIE 무기 인스턴스에만 넣은 값(변경 실행). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double OverrideDelaySecs = 0.0;

	/** 사격 직전 heat의 발별 최대 차이. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxShotHeatDiff = 0.0;

	/** 마지막 발 이후 같은 순번 프레임끼리 heat 최대 차이. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxRecoveryHeatDiff = 0.0;

	/** 회복 곡선에서 비교한 프레임 수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ComparedFrames = 0;

	/** 실측 회복 시간(초, 못 돌아오면 -1). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BaseRecovery = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double OverrideRecovery = -1.0;

	/** 변경 값으로 시뮬(실제 Lyra 동작) 예측한 회복 시간. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedActualRecovery = -1.0;

	/** 변경 값으로 시뮬(버그 수정 가정: 마지막 발 기준 delay) 예측한 회복 시간. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PredictedFixedRecovery = -1.0;

	/** 실측 두 곡선이 같고(허용 1e-3), 수정 모드라면 달라졌어야 하면 true = 버그 재현. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bDelayIgnored = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

namespace LyraTuner::PIE
{
	/**
	 * PIE 기록의 사격 시각을 시뮬레이터에 그대로 재생해 발별 heat·각도를 비교하고,
	 * 틱 순서·정상 상태 배율·연사 간격·회복 시간 가정을 판정한다. 에셋은 읽기만 한다.
	 * @param Log PIE 기록(사격 2발 이상).
	 * @param bAiming 조준 사격이었는지(시뮬 배율 계산용).
	 * @param bTapFire 단발 무기를 입력 연타로 쐈는지. 연타 간격은 무기 값이 아니므로 간격 판정을 생략한다.
	 * @param ParamOverrides PIE 무기 인스턴스에 덮어쓴 값(프로퍼티 이름 → 값). 시뮬 입력에도 똑같이 넣는다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIECompareReport, FString> CompareWithSim(const FTunerPIESpreadLog& Log, bool bAiming, bool bTapFire = false,
		const TMap<FString, double>& ParamOverrides = TMap<FString, double>());

	/**
	 * 회복 지연만 다른 두 PIE 기록을 비교해 delay가 무시되는지 판정한다. 에셋은 읽기만 한다.
	 * @param Base 에셋 값으로 쏜 기록.
	 * @param Override 같은 조건에서 PIE 인스턴스의 SpreadRecoveryCooldownDelay만 OverrideDelaySecs로 바꿔 쏜 기록.
	 * @param bAiming 조준 사격이었는지(시뮬 예측용).
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIEDelayCheckReport, FString> CompareDelayRuns(const FTunerPIESpreadLog& Base, const FTunerPIESpreadLog& Override,
		double OverrideDelaySecs, bool bAiming);
}

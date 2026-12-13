#pragma once

#include "CoreMinimal.h"
#include "TunerChangeProposal.h"
#include "TunerTargetSearch.h"
#include "Templates/ValueOrError.h"

#include "TunerRecoilSim.generated.h"

/**
 * v0.7 S3 반동 시뮬레이터·목표 탐색. 수식은 런타임과 같은 FTunerRecoilModel(LyraTunerRuntime)을 쓰지만,
 * 이 헤더는 Editor 타입만 노출한다(MCP 모듈이 include해도 Runtime 의존이 필요 없음).
 */

/** 반동 지표. */
UENUM(BlueprintType)
enum class ETunerRecoilMetric : uint8
{
	/** ShotCount발째를 쏜 직후 누적 수직 반동(도, 위 +). 연사 중 회복을 뺀 값. */
	AccumVerticalAtShot,
	/** 1~ShotCount발 동안 누적 수평 반동(yaw)의 최대 - 최소(도, 시작 0 포함). */
	HorizontalSwayWidth,
	/** 마지막 발 이후 누적 반동이 0으로 돌아오기까지 걸린 시간(초). 못 돌아오면 지표 없음. */
	RecoveryTime,
	/**
	 * v0.7 S5 점사 1회 시간(초): 점사 첫 발 ~ 다음 점사가 가능해진 시각(차단 해제) = (N-1)×발사 간격 + 쿨다운(틱 양자화).
	 * 탭 입력 가정(첫 발 프레임 뒤로 입력을 뗌). 점사 끔(BurstCount 0)이거나 ShotCount < BurstCount면 지표 없음.
	 */
	BurstCycleTime,
};

/** 반동 목표. 필드는 MCP 인자라 전부 채운다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilTargetSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerRecoilMetric Metric = ETunerRecoilMetric::AccumVerticalAtShot;

	/** 연사 발 수(1 이상). 예: 10. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 ShotCount = 10;

	/** 발사 간격(초). 0 이하면 무기 FireDelayTimeSecs((ceil+1)프레임 모델, 탄퍼짐 시뮬과 같음). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double FireIntervalSecs = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerCompare Compare = ETunerCompare::LessEqual;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double Target = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double Tolerance = 0.0;
};

/** 한 발의 반동 기록. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilShot
{
	GENERATED_BODY()

	/** 1부터 센다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotIndex = 0;

	/** 첫 발 기준 시각(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	/** 이 발의 킥(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double KickPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double KickYaw = 0.0;

	/** 이 발의 킥 직전 누적 반동(도, 그 전 틱까지의 회복 반영). PIE 사격 직전 조준과 비교하는 값(v0.7 S4). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PreAccumPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PreAccumYaw = 0.0;

	/** 이 발을 쏜 직후 누적 반동(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double AccumPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double AccumYaw = 0.0;
};

/** 반동 시뮬레이션 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilSimResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerRecoilShot> Shots;

	/** 마지막 발 이후 누적이 0으로 돌아온 시간(초). 못 돌아오면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double RecoveryTimeSecs = -1.0;

	/** 틱 경계로 양자화된 실효 발사 간격(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double EffectiveFireIntervalSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Assumptions;

	/** 점사 발 수(0 = 점사 끔, v0.7 S5). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 BurstCount = 0;

	/** 점사 쿨다운(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BurstCooldownSecs = 0.0;

	/** 점사 안 발 간격(초) = 기본 발사 간격 - 1프레임(재활성화가 어빌리티 끝 프레임에 일어남, PIE 확인 12-11). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BurstShotIntervalSecs = 0.0;

	/** 점사마다 차단 해제 시각(첫 발 기준 초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<double> BurstUnblockTimesSecs;

	/** 점사 1회 시간(첫 점사 첫 발 ~ 해제, 초). 없으면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BurstCycleTimeSecs = -1.0;
};

/** 무기 하나의 반동 시뮬레이션과 표. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	/** 쓴 전투 프로필 에셋 경로. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ProfilePath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerRecoilSimResult Result;

	/** 지표 3개(누적 수직, 수평 흔들림 폭, 회복 시간)와 발별 표(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 반동 스탯 하나를 바꿔 목표를 맞추는 탐색 결과. 에셋은 바꾸지 않는다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilSearchResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName StatId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CurrentValue = 0.0;

	/** 제안 값. bFound가 false면 목표에 가장 가까운 값(참고용). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CandidateValue = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFound = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bAlreadySatisfied = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerMetricEval Before;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerMetricEval After;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerRecoilSimResult BeforeSim;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerRecoilSimResult AfterSim;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Evaluations = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Message;
};

/** 반동 목표 -> 후보 값 -> 변경안. 적용은 ApplyChange 승인 뒤. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerRecoilSuggestion
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerRecoilSearchResult Search;

	/** 변경 전/후/목표 표(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;

	/** 변경안을 만들었는지. 이미 충족·해 없음이면 false. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bProposed = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerChangeProposal Proposal;
};

namespace LyraTuner::Recoil
{
	/** 반동 스탯 접근기 종류(FTunerStatDesc::AccessorType) = "CombatProfile". */
	LYRATUNEREDITOR_API FName GetAccessorType();

	/**
	 * 무기 Id의 전투 프로필 에셋 경로(/LyraTuner/ 아래, WeaponInstanceClass가 그 무기 인스턴스 클래스).
	 * 없으면 오류(프로필 없는 무기는 반동 튜닝 거부). 같은 클래스를 가리키는 프로필이 둘 이상이어도 오류.
	 */
	LYRATUNEREDITOR_API TValueOrError<FString, FString> FindProfileForWeapon(FName WeaponId);

	/** 지표 하나를 계산해 목표와 비교한다. */
	LYRATUNEREDITOR_API FTunerMetricEval EvaluateMetric(const FTunerRecoilSimResult& Result, const FTunerRecoilTargetSpec& Spec);

	/** 무기의 프로필을 읽어(에셋 읽기만) ShotCount발 연사를 시뮬레이션하고 표를 만든다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerRecoilReport, FString> SimulateWeapon(FName WeaponId, int32 ShotCount, double FireIntervalSecs);

	/**
	 * SimulateWeapon과 같되 프로필 값 일부를 바꿔 본다(에셋은 쓰지 않음, v0.7 S6 무기 생성 미리보기).
	 * PropertyOverrides: 프로필 프로퍼티 이름(StatDesc.PropertyPath) -> 값. 모르는 이름이면 오류.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerRecoilReport, FString> SimulateWeaponOverride(FName WeaponId, int32 ShotCount, double FireIntervalSecs,
		const TMap<FString, double>& PropertyOverrides);

	/**
	 * 반동 스탯(AccessorType = CombatProfile) 하나로 목표를 맞추는 값을 찾는다(시뮬레이터에서만, 에셋 읽기만).
	 * 스탯의 프로필 -> 프로필의 무기 인스턴스 클래스 -> 무기 Id로 거슬러 가고, 그 무기의 프로필이 이 프로필 하나인지 확인한다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerRecoilSearchResult, FString> SearchStatForTarget(FName StatId, const FTunerRecoilTargetSpec& Spec);

	/** 탐색 후 찾았으면 변경안(Proposed)을 만든다. 이미 충족·해 없음이면 표만. SourceIds는 탐색 전에 검사. */
	LYRATUNEREDITOR_API TValueOrError<FTunerRecoilSuggestion, FString> SuggestForTarget(FName StatId, const FTunerRecoilTargetSpec& Spec,
		const FString& Reason, const TArray<FString>& SourceIds = TArray<FString>());
}

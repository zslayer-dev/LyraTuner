#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"
#include "Templates/ValueOrError.h"
#include "TunerSpreadSim.generated.h"

/** 시뮬레이션 시작 heat. */
UENUM(BlueprintType)
enum class ETunerSpreadStartHeat : uint8
{
	/** 최소 heat. 장착 후 몇 초 지나 회복이 끝난 상태. */
	Cold,
	/** heat 범위의 중간. Lyra OnEquipped 직후 상태. */
	Equip,
};

/** 회복(쿨다운) 시작 조건. */
UENUM(BlueprintType)
enum class ETunerSpreadRecoveryMode : uint8
{
	/** 실제 Lyra 동작: LastFireTime이 갱신되지 않아 월드 시간 > delay이면 매 틱 회복. */
	LyraActual,
	/** 비교용: 마지막 발 이후 delay가 지나야 회복. Lyra가 의도한 동작으로 추정. */
	FixedLastFireTime,
};

/** 무기 하나의 탄퍼짐 입력값. 에셋에서 읽은 사본이며, 탐색할 때는 이 사본만 바꾼다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSpreadParams
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	/** heat → 퍼짐 각도(도). */
	UPROPERTY()
	FRichCurve HeatToSpread;

	/** heat → 한 발당 heat 증가량. */
	UPROPERTY()
	FRichCurve HeatToHeatPerShot;

	/** heat → 초당 heat 감소량. */
	UPROPERTY()
	FRichCurve HeatToCoolDownPerSecond;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SpreadRecoveryCooldownDelay = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bAllowFirstShotAccuracy = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier_Aiming = 1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier_StandingStill = 1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier_Crouching = 1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier_JumpingOrFalling = 1.0;

	/** 발사 어빌리티의 FireDelayTimeSecs. 어빌리티 1회 지속 시간 = 연사 최소 간격. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireDelayTimeSecs = 0.0;

	/** 아래는 커브에서 계산한 값. Lyra ComputeHeatRange·ComputeSpreadRange와 같은 방식. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MinHeat = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxHeat = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MinSpread = 0.0;

	/** 커브를 바꾼 뒤 MinHeat·MaxHeat·MinSpread를 다시 계산한다. */
	void RecomputeRanges();
};

/** 사격 조건. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerFireScenario
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 ShotCount = 10;

	/** 발사 간격(초). 0 이하이면 무기의 FireDelayTimeSecs를 쓴다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double FireIntervalSecs = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double TickDeltaSecs = 1.0 / 60.0;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bAiming = true;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bStandingStill = true;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bCrouching = false;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bJumpingOrFalling = false;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerSpreadStartHeat StartHeat = ETunerSpreadStartHeat::Cold;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	ETunerSpreadRecoveryMode RecoveryMode = ETunerSpreadRecoveryMode::LyraActual;

	/**
	 * 같은 프레임에서 무기 Tick(회복·첫 발 판정)이 발사보다 먼저인지.
	 * 기본 false: PIE 실측으로 발사(PC 입력 처리) → 무기 Tick 순서 확인(12-04, 내부 조사 노트 "PIE 실측").
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bTickBeforeFire = false;

	/**
	 * 발사 간격에 재활성화 1틱을 더할지. 발사 어빌리티는 타이머 만료 프레임에 끝나고 다음 프레임 입력 처리에서
	 * 다시 활성화되므로 실제 간격은 (ceil(간격/틱)+1)틱. 기본 true(PIE 60fps 실측 0.12s → 9틱 = 0.15s).
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bReactivationFrame = true;

	/**
	 * 실측 사격 시각 재생(첫 발 기준 초, 오름차순). 비어 있지 않으면 ShotCount·간격 대신 이 시각에 쏜다.
	 * 각 시각 이상인 첫 틱에 쏜다. PIE 비교용.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	TArray<double> ShotTimesSecs;

	/** 시작 시점의 월드 시간(초). LyraActual 모드에서 회복 조건(월드 시간 > delay)에 쓴다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double StartWorldTimeSecs = 10.0;

	/** 마지막 발 이후 회복을 더 돌려 볼 시간(초). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double PostFireSimSecs = 3.0;
};

/** 한 발의 기록. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerShotSample
{
	GENERATED_BODY()

	/** 1부터 센다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotIndex = 0;

	/** 첫 발 기준 시각(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	/** 이 발을 쏠 때의 heat(AddSpread 전). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Heat = 0.0;

	/** 배율 적용 전 각도(도). Lyra Debug_CurrentSpreadAngle에 해당. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BaseSpreadAngle = 0.0;

	/** 배율. Lyra Debug_CurrentSpreadAngleMultiplier에 해당(첫 발 정확도면 0). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFirstShotAccuracy = false;

	/** 실제 탄이 퍼지는 각도(도) = BaseSpreadAngle × Multiplier. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FinalSpreadAngle = 0.0;
};

/** 시뮬레이션 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSpreadSimResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerShotSample> Shots;

	/** 마지막 발 이후 최소 퍼짐으로 돌아온 시각(초, 마지막 발 기준). 못 돌아오면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double RecoveryTimeSecs = -1.0;

	/** 요청한 발사 간격(초). 입력값 또는 FireDelayTimeSecs. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireIntervalSecs = 0.0;

	/** 틱 경계로 양자화된 실효 발사 간격(초). 예: 0.12s, 60fps → 8틱 = 0.1333s. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double EffectiveFireIntervalSecs = 0.0;

	/** 결과를 읽을 때 알아야 할 가정. 리포트에 그대로 표시한다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Assumptions;
};

namespace LyraTuner::Spread
{
	/** 시뮬레이터가 지원하는 무기 Id: Lyra 무기("Rifle", "Pistol") + 등록된 생성 무기(v0.6, 예: "Revolver"). */
	LYRATUNEREDITOR_API TArray<FName> GetSupportedWeapons();

	/**
	 * 생성 무기를 시뮬·PIE 대상으로 등록한다(v0.6 S5). 경로는 사본 BP 생성 클래스(".<이름>_C").
	 * 같은 Id면 교체한다. 기반 무기 Id와 겹치거나 기반 무기가 없거나 경로가 비면 오류.
	 */
	LYRATUNEREDITOR_API TValueOrError<void, FString> RegisterGeneratedWeapon(FName WeaponId, FName BaseWeapon, const FString& InstanceClassPath,
		const FString& FireAbilityClassPath, const FString& ItemDefClassPath);

	/** 생성 무기 등록 해제. 해제했으면 true. 기반 무기는 건드리지 않는다. */
	LYRATUNEREDITOR_API bool UnregisterGeneratedWeapon(FName WeaponId);

	/** 등록된 생성 무기면 true. */
	LYRATUNEREDITOR_API bool IsGeneratedWeapon(FName WeaponId);

	/** 기반 무기 Id(Lyra 무기는 자기 자신). 모르면 NAME_None. */
	LYRATUNEREDITOR_API FName GetBaseWeapon(FName WeaponId);

	/** 아이템 정의 BP 생성 클래스 경로(PIE 지급용). 모르면 빈 문자열. */
	LYRATUNEREDITOR_API FString GetItemDefClassPath(FName WeaponId);

	/** 무기 인스턴스·발사 어빌리티 CDO에서 탄퍼짐 입력값을 리플렉션으로 읽는다. 에셋은 바꾸지 않는다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerSpreadParams, FString> ReadSpreadParams(FName WeaponId);

	/** 무기 인스턴스 경로(StatDesc.ObjectPath)에 해당하는 시뮬레이터 무기 Id. 없으면 NAME_None. */
	LYRATUNEREDITOR_API FName FindWeaponForObjectPath(const FString& ObjectPath);

	/** 무기 Id의 무기 인스턴스 BP 생성 클래스 경로. 지원하지 않으면 빈 문자열. */
	LYRATUNEREDITOR_API FString GetInstanceClassPath(FName WeaponId);

	/** 무기 인스턴스 프로퍼티 이름(StatDesc.PropertyPath)에 해당하는 입력값을 읽는다. 지원하지 않으면 오류. */
	LYRATUNEREDITOR_API TValueOrError<double, FString> GetParam(const FTunerSpreadParams& Params, const FString& PropertyPath);

	/** 입력값 사본을 바꾼다(탐색용). 에셋은 건드리지 않는다. 지원하지 않으면 오류. */
	LYRATUNEREDITOR_API TValueOrError<void, FString> SetParam(FTunerSpreadParams& Params, const FString& PropertyPath, double Value);

	/** 틱 단위로 사격을 시뮬레이션한다. 순수 계산이며 에셋·월드를 건드리지 않는다. */
	LYRATUNEREDITOR_API FTunerSpreadSimResult Simulate(const FTunerSpreadParams& Params, const FTunerFireScenario& Scenario);
}

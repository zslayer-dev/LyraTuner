#pragma once

#include "CoreMinimal.h"

#include "TunerStatDesc.generated.h"

/** 값을 적용한 뒤 게임에 반영되려면 필요한 조치. */
UENUM(BlueprintType)
enum class ETunerPostApplyAction : uint8
{
	/** 즉시 반영. */
	None,
	/** 무기 인스턴스 값: 무기를 다시 장착해야 반영. */
	ReEquipWeapon,
	/** 아이템 스탯: 새로 생성된 아이템부터 반영. */
	NewItemOnly,
};

/** 튜닝 가능한 스탯 하나의 설명: 위치, 접근 방식, 안전 범위. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerStatDesc
{
	GENERATED_BODY()

	/** 고유 Id. 예: "Rifle.AimingSpreadMultiplier". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName StatId;

	/** 기획자에게 보여 줄 이름. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FText DisplayName;

	/** 이 스탯을 읽고 쓰는 접근기 종류. 예: "PropertyPath". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName AccessorType;

	/** 접근기가 찾을 오브젝트 또는 클래스 경로. 예: 블루프린트 생성 클래스 경로. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ObjectPath;

	/** 오브젝트 안의 프로퍼티 경로. 예: "SpreadAngleMultiplier_Aiming". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString PropertyPath;

	/** 안전 범위 하한(포함). C++에서 강제한다. 엔진 ClampMin/Max는 리플렉션 쓰기에서 적용되지 않는다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Min = 0.0;

	/** 안전 범위 상한(포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Max = 0.0;

	/** 적용 후 필요한 조치. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerPostApplyAction PostApply = ETunerPostApplyAction::None;

	/** 정수 스탯(예: BurstCount). true면 변경안 값이 정수가 아니면 거부한다(접근기 쓰기가 승인 뒤에 거부하기 전에, v0.7 S5). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bInteger = false;

	bool IsInRange(double Value) const { return Value >= Min && Value <= Max; }
};

/** 스탯 설명과 지금 읽은 값. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerStatValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerStatDesc Stat;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CurrentValue = 0.0;
};

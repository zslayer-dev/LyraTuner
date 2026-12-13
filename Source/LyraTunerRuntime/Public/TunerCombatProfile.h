#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "TunerBurstGate.h"
#include "TunerRecoilModel.h"

#include "TunerCombatProfile.generated.h"

/**
 * v0.7 무기 하나의 전투 부품 값(반동·점사). Lyra 무기 에셋은 그대로 두고, 이 에셋이 무기 인스턴스 클래스를 가리킨다.
 * 에셋 위치: /LyraTuner/Combat/CP_<WeaponId>. 값 변경은 LyraTuner 승인 경로로만(MCP set_properties 금지).
 */
UCLASS(BlueprintType)
class LYRATUNERRUNTIME_API UTunerCombatProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 이 프로필을 쓰는 무기 인스턴스 클래스(예: B_WeaponInstance_Rifle_C). 자식 클래스에도 적용된다. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon")
	TSoftClassPtr<UObject> WeaponInstanceClass;

	/** 발마다 위로 올라가는 각도(도). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil", meta = (ClampMin = "0", ClampMax = "10", Units = "Degrees"))
	float VerticalKickDeg = 0.0f;

	/** 발마다 좌우로 흔들리는 최대 각도(도, ±). 방향은 PatternSeed로 정해진다. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil", meta = (ClampMin = "0", ClampMax = "10", Units = "Degrees"))
	float HorizontalKickDeg = 0.0f;

	/** 첫 발 킥 배율(완전히 회복된 뒤 첫 발). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil", meta = (ClampMin = "0", ClampMax = "5"))
	float FirstShotScale = 1.0f;

	/** 마지막 발 뒤 회복 시작까지 시간(초). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil", meta = (ClampMin = "0", ClampMax = "5", Units = "Seconds"))
	float RecoveryDelay = 0.0f;

	/** 회복 속도(도/초). 누적 반동까지만 되돌린다. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil", meta = (ClampMin = "0", ClampMax = "360"))
	float RecoveryRateDegPerSec = 0.0f;

	/** 좌우 패턴 시드. 같은 시드면 같은 발은 항상 같은 방향. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	int32 PatternSeed = 0;

	/** 점사 발 수(0 = 끔). 누르면 이 발 수까지 쏘고 막힌다(FTunerBurstGate). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Burst", meta = (ClampMin = "0", ClampMax = "10"))
	int32 BurstCount = 0;

	/** 점사 마지막 발부터 다음 점사가 가능해질 때까지 시간(초). 해제에는 입력을 한 번 뗀 것도 필요. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Burst", meta = (ClampMin = "0", ClampMax = "5", Units = "Seconds"))
	float BurstCooldown = 0.0f;

	FTunerRecoilParams ToRecoilParams() const;

	FTunerBurstParams ToBurstParams() const;

	/** 반동·점사 값 전체 검증. */
	bool IsValidProfile(FString& OutError) const;
};

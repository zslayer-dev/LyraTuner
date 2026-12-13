#pragma once

#include "CoreMinimal.h"

/** 반동 파라미터(UTunerCombatProfile에서 복사). 각도 단위는 도(°), 시간은 초. */
struct FTunerRecoilParams
{
	float VerticalKickDeg = 0.0f;
	float HorizontalKickDeg = 0.0f;
	float FirstShotScale = 1.0f;
	float RecoveryDelay = 0.0f;
	float RecoveryRateDegPerSec = 0.0f;
	int32 PatternSeed = 0;
};

/** 반동 누적 상태. 런타임(subsystem)과 시뮬레이터가 같은 상태 전이를 쓴다. */
struct FTunerRecoilState
{
	/** 아직 회복되지 않은 누적 반동(pitch 위쪽 +, yaw 오른쪽 +). */
	double AccumPitch = 0.0;
	double AccumYaw = 0.0;
	/** 연사 안에서 다음 발의 번호(0 = 첫 발). 누적이 0으로 돌아오면 0으로 초기화. */
	int32 ShotIndex = 0;
	/** 마지막 발 시각. 아직 쏜 적 없으면 음수. */
	double LastShotTime = -1.0;
};

/** 프로필 값 허용 범위. UTunerCombatProfile의 ClampMin/ClampMax와 같은 값. */
namespace TunerCombatLimits
{
	inline constexpr float MaxKickDeg = 10.0f;
	inline constexpr float MaxFirstShotScale = 5.0f;
	inline constexpr float MaxRecoveryDelay = 5.0f;
	inline constexpr float MaxRecoveryRate = 360.0f;
	inline constexpr int32 MaxBurstCount = 10;
	inline constexpr float MaxBurstCooldown = 5.0f;
}

/**
 * v0.7 반동 수식(순수 함수, UObject 없음). 런타임 적용과 시뮬레이터가 같이 쓴다.
 * - 킥: pitch = 수직 × s, yaw = 수평 × s × [-1, 1] 난수. s = 첫 발이면 첫 발 배율, 아니면 1.
 * - 난수는 시드와 발 번호만으로 정해진다(발마다 FRandomStream을 새로 만듦) -> 호출 순서와 상관없이 같은 발은 같은 값.
 * - 회복: 마지막 발 + 회복 지연 이후, 누적 반동 벡터를 0 쪽으로 초당 회복 속도만큼 되돌린다. 누적량을 넘지 않는다.
 */
struct LYRATUNERRUNTIME_API FTunerRecoilModel
{
	/** 발 번호 ShotIndex의 킥(X = pitch, Y = yaw, 도). */
	static FVector2D ComputeKick(const FTunerRecoilParams& Params, int32 ShotIndex);

	/** 한 발을 쏜다: 킥을 돌려주고 상태에 누적한다. */
	static FVector2D ApplyShot(const FTunerRecoilParams& Params, FTunerRecoilState& State, double Now);

	/**
	 * Now 시점까지 DeltaTime 동안의 회복량(X = pitch, Y = yaw, 누적을 줄이는 방향이라 부호가 누적과 반대)을 돌려주고 상태에서 뺀다.
	 * 회복 구간은 [LastShotTime + RecoveryDelay, Now]와 [Now - DeltaTime, Now]가 겹치는 시간만큼이다.
	 */
	static FVector2D Recover(const FTunerRecoilParams& Params, FTunerRecoilState& State, double Now, double DeltaTime);

	/** 값 검증. NaN·음수·범위 밖이면 false와 이유. */
	static bool Validate(const FTunerRecoilParams& Params, FString& OutError);

	/** 점사 필드 검증(로직은 S5). */
	static bool ValidateBurst(int32 BurstCount, float BurstCooldown, FString& OutError);
};

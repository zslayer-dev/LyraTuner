#pragma once

#include "CoreMinimal.h"

/** 점사 파라미터(UTunerCombatProfile에서 복사). BurstCount 0이면 점사 끔. */
struct FTunerBurstParams
{
	int32 BurstCount = 0;
	float BurstCooldown = 0.0f;

	bool IsEnabled() const { return BurstCount > 0; }
};

/** 게이트가 subsystem에 시키는 일. */
enum class ETunerBurstAction : uint8
{
	None,
	/** 무기 발사 어빌리티 태그를 막는다(BlockAbilitiesWithTags). */
	Block,
	/** 막은 태그를 푼다(UnBlockAbilitiesWithTags). */
	Unblock,
	/** 다음 틱에 같은 어빌리티를 다시 활성화한다(TryActivateAbility). */
	Reactivate,
};

enum class ETunerBurstPhase : uint8
{
	/** 점사 중 아님. 다음 커밋이 새 점사의 첫 발. */
	Idle,
	/** 점사 중. ShotsInBurst발을 쐈고 BurstCount발까지 재활성화한다. */
	Firing,
	/** BurstCount발을 다 쏴서 막힌 상태. 쿨다운 경과 + 입력 해제를 보면 풀린다. */
	Cooldown,
};

/**
 * v0.7 S5 점사 게이트 상태 전이(순수 함수, UObject 없음). subsystem과 시뮬레이터가 같이 쓴다.
 * - 첫 커밋부터 센다. BurstCount발째 커밋에서 Block, 그 전에는 어빌리티가 끝날 때마다 Reactivate.
 * - 쿨다운은 마지막 발 시각부터 센다. 해제 조건 = 쿨다운 경과 && 마지막 발 이후 입력이 떼어진 틱을 본 적 있음
 *   (탭 연타에도 결정적, 누른 채로는 다음 점사 없음).
 * - Block은 횟수를 세므로(AbilitySystemComponent_Abilities.cpp:1456) 이미 막았으면 다시 Block하지 않고, 막은 경우에만 Unblock한다.
 * - Reset(교체·사망·탄 부족)은 막혀 있을 때만 Unblock을 돌려준다 -> 차단 잔류 없음.
 */
struct LYRATUNERRUNTIME_API FTunerBurstGate
{
	/** 쿨다운 비교 여유(초). 월드 시간 누적 오차로 한 프레임 밀리지 않게. */
	static constexpr double TimeEpsilon = 1.0e-4;

	ETunerBurstPhase Phase = ETunerBurstPhase::Idle;
	/** 이번 점사에서 쏜 발 수. */
	int32 ShotsInBurst = 0;
	/** 마지막 발 시각. 아직 없으면 음수. */
	double LastShotTime = -1.0;
	/** 지금 태그를 막고 있는지. */
	bool bBlocked = false;
	/** 마지막 발 이후 입력이 떼어진 틱을 봤는지. */
	bool bSawRelease = false;

	/** 발사 커밋. BurstCount발째면 Block(이미 막았으면 None). BurstCount 0이면 진행 중 점사를 Reset. */
	ETunerBurstAction OnCommit(const FTunerBurstParams& Params, double Now);

	/** 발사 어빌리티가 끝남. 점사 중이고 아직 BurstCount발이 안 됐으면 Reactivate. */
	ETunerBurstAction OnAbilityEnded(const FTunerBurstParams& Params) const;

	/** 매 틱. 쿨다운 중이면 입력 해제를 기록하고, 해제 조건이 되면 Idle로 돌아가며 Unblock. */
	ETunerBurstAction OnTick(const FTunerBurstParams& Params, double Now, bool bInputPressed);

	/** 점사 초기화(무기 교체·사망·탄 부족·끔). 막혀 있었으면 Unblock. */
	ETunerBurstAction Reset();

	bool IsActive() const { return Phase != ETunerBurstPhase::Idle; }
};

/** 점사 일정(시뮬레이터용). 시각은 첫 발 기준 초, 틱 경계 값. */
struct FTunerBurstSchedule
{
	/** 총 ShotCount발의 발사 시각. */
	TArray<double> ShotTimesSecs;
	/** 각 점사의 차단 해제 시각(끝까지 쏜 점사만). */
	TArray<double> UnblockTimesSecs;
	/** 첫 점사의 첫 발 ~ 차단 해제(초). 첫 점사를 끝까지 못 쏘면(ShotCount < BurstCount) 또는 점사 끔이면 -1. */
	double FirstCycleSecs = -1.0;
};

/**
 * 점사 일정을 FTunerBurstGate로 만든다(런타임과 같은 상태 전이).
 * 가정(탭 입력): 첫 발 프레임 뒤로 입력을 떼고, 차단이 풀린 다음 틱에 다시 누른다.
 * 점사 안의 간격은 TicksPerShot(호출자가 정함: 시뮬레이터는 기본 발사 간격 - 1프레임, 재활성화가 어빌리티 끝 프레임에 일어나므로)이고, 다음 점사 첫 발은
 * max(해제 틱 + 1, 마지막 발 + TicksPerShot)(앞 발 어빌리티가 끝나야 다시 활성화).
 * 점사 끔이면 TicksPerShot 간격 그대로.
 */
LYRATUNERRUNTIME_API FTunerBurstSchedule TunerMakeBurstSchedule(const FTunerBurstParams& Params, int32 ShotCount, int32 TicksPerShot, double TickDeltaSecs);

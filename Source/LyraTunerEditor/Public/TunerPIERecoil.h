#pragma once

#include "CoreMinimal.h"

#include "TunerPIERecoil.generated.h"

/**
 * v0.7 S4 PIE 반동 검증 결과. 실측 사격 시각을 반동 시뮬(FTunerRecoilModel, 런타임과 같은 수식)에 재생해
 * 발마다 "킥 직전 누적 반동"을 시뮬·클라 컨트롤 회전·데디 서버 PC 회전으로 비교한다.
 * 이 헤더는 Editor 타입만 쓴다(MCP 모듈이 include해도 Runtime 의존이 필요 없음).
 */

/** 발 하나: 킥 직전 누적 반동(도, 연사 첫 발 직전 조준 기준). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIERecoilRow
{
	GENERATED_BODY()

	/** 1부터. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotIndex = 0;

	/** 첫 발 기준 시각(초, 틱 경계로 맞춤). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimYaw = 0.0;

	/** 클라 사격 활성화 때(킥 전) 컨트롤 회전 - 기준. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ClientPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ClientYaw = 0.0;

	/** 서버 같은 번호 사격이 있는지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bHasServer = false;

	/** 서버 사격 커밋 때 서버 PC 컨트롤 회전 - 클라 기준(이동 RPC 압축 오차 포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ServerPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ServerYaw = 0.0;

	/**
	 * 서버가 회복 1프레임 늦은 시뮬 값(발사 2틱 전 끝 누적)과 맞음. 회복은 tickable 단계라
	 * 그 프레임 이동 RPC가 나간 뒤에 적용되어 서버에 1프레임 늦게 닿는다(v0.7 S6.5, 히트스캔은 클라 타깃 데이터라 판정 영향 없음).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bServerFrameLag = false;

	/**
	 * 서버가 킥 직전 값이 아니라 같은 발 프레임의 킥 직후 클라 조준(그 틱 끝 누적)과 맞음. 서버가 그 프레임 이동 RPC를
	 * 사격 RPC보다 먼저 처리하면 생기는 기록 순서 차이(v0.7 영상 12-12 실측, 2차 연사 10발 중 1발). 판정은 클라 타깃 데이터라 영향 없음.
	 * 다음 발이 바로 다음 틱이면(간격 1틱) 한 발 통째로 이른 것과 구별할 수 없어 허용하지 않는다.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bServerSameFrameKick = false;

	/**
	 * 시뮬과의 최대 차이(도, pitch·yaw, 클라와 서버). 서버 쪽은 킥 직전 값과 회복 1프레임 늦은 값 중 가까운 쪽과의 차이
	 * (bServerFrameLag면 늦은 값 기준이라 ServerPitch - SimPitch보다 작다).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ErrorDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;
};

/** 프레임 하나의 반동 궤적(프레임 끝 = 킥·회복 뒤, 도, 기준 대비). 겹침 그래프용. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIERecoilTick
{
	GENERATED_BODY()

	/** 첫 발 기준 시각(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimYaw = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PiePitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double PieYaw = 0.0;
};

/** 연사 하나의 반동 비교. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIERecoilReport
{
	GENERATED_BODY()

	/** 연사 번호(1부터). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Volley = 1;

	/** 비교에 쓴 프로필 에셋 경로와 그때 값(연사가 끝난 시점에 읽음). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ProfilePath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ParamsText;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ToleranceDeg = 0.01;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIERecoilRow> Rows;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIERecoilTick> Trajectory;

	/** 발별 최대 차이(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxShotErrorDeg = 0.0;

	/** 프레임 궤적 최대 차이(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxTrajectoryErrorDeg = 0.0;

	/** 연사 시작 이후 서버 사격이 클라 발 수와 같아 서버도 비교했는지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bServerCompared = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ServerShotCount = 0;

	/** 서버가 킥 직전 값이 아니라 회복 1프레임 늦은 값(2틱 전 끝)과 맞아 통과한 발 수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ServerLagShotCount = 0;

	/** 서버가 같은 발 프레임의 킥 직후 조준(이동 RPC 먼저 처리)과 맞아 통과한 발 수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ServerSameFrameShotCount = 0;

	/** 첫 발 킥(= 2발 직전 누적 pitch, 도). 승인 뒤 2차 연사에서 새 값이 반영됐는지 보는 값. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimFirstKickDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredFirstKickDeg = 0.0;

	/** 마지막 발 뒤 누적이 0으로 돌아온 시간(초). 못 돌아오면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimRecoverySecs = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeasuredRecoverySecs = -1.0;

	/** 연사 기록 마지막 프레임의 남은 반동(도, 기준 대비). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ResidualPitchDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ResidualYawDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FrameDeltaSecs = 0.0;

	/** 발별 전부 허용 안. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bShotsPass = false;

	/** 궤적 전부 허용 안. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bTrajectoryPass = false;

	/** 회복 시간 차 ≤ 1프레임이고 남은 반동 ≤ 허용. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bRecoveryPass = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 점사 하나의 실측(v0.7 S5). 시각은 실행 첫 점사 첫 발 기준(초). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEBurstRow
{
	GENERATED_BODY()

	/** 1부터. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Burst = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Shots = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FirstShotSecs = 0.0;

	/** 점사 안 발 간격 중 시뮬과 가장 많이 다른 값(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxIntervalErrorSecs = 0.0;

	/** 차단 해제 시각. 해제가 없으면(초기화로 끝남·끝까지 못 쏨) -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double UnblockSecs = -1.0;

	/** 점사 1회 시간(첫 발 ~ 해제). 없으면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double CycleSecs = -1.0;

	/** 끝까지 쏜 점사(발 수 = BurstCount, 차단 걸림)인지. 비교는 이 점사만. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bFull = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;
};

/** 점사 초기화 하나의 실측. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEBurstReset
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TimeSecs = 0.0;

	/** swap / ability-gone / cancelled / activate-failed / disabled / unbind. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Reason;

	/** 초기화 직후 막은 태그가 아직 막혀 있었는지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bResidue = false;

	/** 초기화 뒤 사격(커밋)이 있었는지(다음 사격 가능). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bShotAfter = false;
};

/** PIE 점사 비교(v0.7 S5): 실측 점사 기록(클라 subsystem) vs 점사 시뮬(FTunerBurstGate, 탭 가정). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEBurstReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 BurstCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BurstCooldownSecs = 0.0;

	/** 시뮬 점사 안 발 간격(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimIntervalSecs = 0.0;

	/** 시뮬 점사 1회 시간(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimCycleSecs = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FrameDeltaSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEBurstRow> Bursts;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEBurstReset> Resets;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 FullBurstCount = 0;

	/** 해제·초기화 직후 차단 잔류 횟수(0이어야 함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ResidueCount = 0;

	/** 끝까지 쏜 점사가 모두 발 수·간격·1회 시간 일치(±1프레임). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bTimingPass = false;

	/** 잔류 0이고 모든 초기화 뒤 사격이 있었음. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bResetPass = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPass = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

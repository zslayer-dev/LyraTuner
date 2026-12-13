#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerPIECompare.h"
#include "TunerPIEKill.h"
#include "TunerPIELog.h"
#include "TunerPIERecoil.h"

#include "TunerPIEDriver.generated.h"

/** PIE 사격 실행 조건. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIERunSpec
{
	GENERATED_BODY()

	/** 맵 경로. ForceStandaloneNetMode가 아닌 맵이어야 한다. 예: "/LyraTuner/Maps/L_LyraTunerRange". */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FString MapPath = TEXT("/LyraTuner/Maps/L_LyraTunerRange");

	/** 서버에서 지급·장착할 아이템 정의 클래스. 비우면 시작 무기. 예: "/ShooterCore/Weapons/Rifle/ID_Rifle.ID_Rifle_C". */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FString ItemDefPath;

	/** 쏠 발 수(1~60). 사격이 이만큼 기록되면 입력을 뗀다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 ShotCount = 10;

	/** 조준(ADS) 상태로 쏠지. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bAim = true;

	/**
	 * 고정 프레임레이트 fps(UEngine::bUseFixedFrameRate, 게임 시간 dt = 1/FixedFps, 실제 시간도 이 속도로 맞춤).
	 * 0이면 실시간. 실행 중에만 켜고 끝나면 원래대로. 에디터 백그라운드 절전도 실행 중에만 끈다.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double FixedFps = 60.0;

	/** 단발 무기(누르고 있어도 1발)면 true: 사격 입력을 1프레임 누름·1프레임 뗌으로 연타한다. 권총(12-04 PIE 확인). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bTapFire = false;

	/** 입력을 뗀 뒤 회복을 관찰할 시간(게임 시간, 초). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double ObserveSecs = 3.0;

	/**
	 * PIE 안의 무기 인스턴스(서버·클라)에만 넣을 값(프로퍼티 이름 → 값). 에셋은 바꾸지 않는다.
	 * 무기를 찾은 직후, 사격 전에 넣고 다시 읽어 확인한다. 시뮬 비교에도 같은 값을 쓴다.
	 * 시뮬레이터 입력으로 지원하는 숫자 프로퍼티만. 예: "SpreadRecoveryCooldownDelay" → 1.0.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	TMap<FString, double> InstanceOverrides;

	/** 연사 횟수(1~2). 2면 1차 연사 → 회복 → (대기) → 2차 연사. 연사마다 그때 값으로 시뮬과 비교한다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 VolleyCount = 1;

	/** 연사 사이에서 ContinueSpreadRun을 기다릴지. 대기 중에 변경안 승인(PIE 즉시 반영)을 한다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bHoldBetweenVolleys = false;

	/** 탄착점을 기록하고 벽에 연사별 색(1차 주황, 2차 청록)으로 남길지. 실행 중에만 Lyra 탄착 디버그 표시를 켠다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bMarkImpacts = false;

	/** PIE 화면 왼쪽 위에 현재 값(PIE 무기 인스턴스에서 읽음)을 표시할 스탯. None이면 표시 안 함. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FName DisplayStatId;

	/** PIE 창 크기(0이면 에디터 기본). 지정하면 창을 화면 왼쪽 위 고정 위치에 띄우고 실행 중 엔진 화면 메시지를 끈다(녹화용). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FIntPoint WindowSize = FIntPoint::ZeroValue;

	/**
	 * 측정 격리: 실행 중에만 LyraTuner 전투 부품(반동·점사)을 끈다(lyratuner.Combat.Enable 0, 끝나면 복원).
	 * 탄퍼짐·처치 측정에 반동이 조준을 움직이지 않게 한다. 탄퍼짐 격리는 InstanceOverrides(조준·정지 배율 0)로 한다.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bDisableCombat = false;

	/**
	 * 처치 확인: 봇 1개를 표적으로 시작 지점 정면 TargetDistanceMeters에 세우고(AI 정지) 가슴을 조준해 쏜다.
	 * 서버 표적 체력 감소를 기록하고 처치하면 그 연사 사격을 멈춘다. 연사마다 GetShotsToKill 예측과 비교한다.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	bool bKillCheck = false;

	/** 처치 확인 표적 거리(m, 시작 지점 기준, 2~9). 측정 맵 벽이 정면 약 10m. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double TargetDistanceMeters = 6.0;

	/**
	 * 이 발 수를 쏜 뒤 서버에서 퀵바 0번 슬롯(시작 무기)으로 바꾼다(0 = 안 바꿈, v0.7 S5 점사 중 교체 검증).
	 * ShotCount보다 작아야 한다. 바꾼 뒤 발 수는 클라 전투 subsystem 커밋 기록으로 세고, 탄퍼짐·반동 비교는 하지 않는다.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	int32 SwapAfterShot = 0;
};

UENUM(BlueprintType)
enum class ETunerPIERunState : uint8
{
	Idle,
	Running,
	Succeeded,
	Failed,
};

/** 마지막 PIE 실행의 상태와 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIERunResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerPIERunState State = ETunerPIERunState::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIERunSpec Spec;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIESpreadLog Log;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIESpreadSummary Summary;

	/** 요약 한 줄 또는 실패 이유. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Message;

	/** 시뮬레이터 예측과 비교했는지(사격 2발 이상, 지원 무기). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bCompared = false;

	/** 비교 결과. 마크다운은 CSV 옆 .md에도 저장된다. 연사가 여러 번이면 마지막 연사. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIECompareReport Compare;

	/** 연사별 비교(연사 2회 실행만). 연사가 끝날 때 그 시점 에셋 값으로 예측한다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIECompareReport> VolleyCompares;

	/** 연사별 실측 탄착 통계(탄착 기록을 켠 실행만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEVolleyImpacts> VolleyImpacts;

	/** 연사 사이에서 ContinueSpreadRun을 기다리는 중. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bWaitingForContinue = false;

	/** 연사별 처치 실측 vs 예측(처치 확인 실행만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEKillVolley> KillVolleys;

	/** 연사별 반동 비교(전투 프로필이 있는 무기만, v0.7 S4). 연사가 끝날 때 그 시점 프로필 값으로 예측한다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIERecoilReport> RecoilCompares;

	/** 점사 비교를 했는지(프로필 점사가 켜진 무기, v0.7 S5). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bBurstCompared = false;

	/** 점사 비교: 점사별 발 수·간격·1회 시간 vs 시뮬, 초기화 뒤 차단 잔류·다음 사격. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIEBurstReport BurstCompare;
};

/** MCP용 가벼운 실행 상태(프레임 배열 제외, 전체 기록은 CSV). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEVerifyStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerPIERunState State = ETunerPIERunState::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIERunSpec Spec;

	/** 요약 한 줄, 진행 단계 또는 실패 이유. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Message;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIESpreadSummary Summary;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bCompared = false;

	/** 시뮬 예측 vs 실측. Markdown을 그대로 보여 주면 된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIECompareReport Compare;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString CsvPath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ReportPath;

	/** 연사별 비교(연사 2회 실행만). 각 Markdown을 보여 주면 된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIECompareReport> VolleyCompares;

	/** 연사별 실측 탄착 통계(조준 방향에서 벗어난 각도 평균·최대). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEVolleyImpacts> VolleyImpacts;

	/** 1차 연사가 끝나 ContinuePIEVerification을 기다리는 중. 이때 변경안을 승인하면 PIE에 바로 반영된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bWaitingForContinue = false;

	/** delay 확인(StartDelayCheck) 결과가 있으면 true. 이때 DelayCheck.Markdown을 보여 주면 된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bDelayCheck = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIEDelayCheckReport DelayCheck;

	/** 처치 확인(StartPIEKillCheck) 연사별 결과. 끝나면 KillMarkdown을 보여 주면 된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEKillVolley> KillVolleys;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString KillMarkdown;

	/**
	 * 연사별 반동 비교(전투 프로필이 있는 무기만): 발마다 킥 직전 누적 반동 시뮬 = 클라 = 서버, 회복 시간.
	 * 각 Markdown을 보여 주면 된다. 프레임 궤적(Trajectory)은 비워 둔다(전체는 CSV 옆 _recoil_traj.csv).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIERecoilReport> RecoilCompares;

	/** 점사 비교를 했는지(v0.7 S5). 했으면 BurstCompare.Markdown을 보여 주면 된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bBurstCompared = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIEBurstReport BurstCompare;
};

namespace LyraTuner::PIE
{
	/**
	 * 무기 Id("Rifle"·"Pistol")로 기본 실행 조건을 만든다: L_LyraTunerRange(측정 맵: NPC·봇 없음, 시작 지점 1개, 정면 10m 벽), 해당 아이템 지급, 고정 60fps, 관찰 3초.
	 * @param ShotCount 1~60.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIERunSpec, FString> MakeRunSpec(FName WeaponId, int32 ShotCount, bool bAim);

	/** 마지막 실행의 가벼운 상태(진행 중이면 마지막 진행 메모). */
	LYRATUNEREDITOR_API FTunerPIEVerifyStatus GetLastRunStatus();

	/**
	 * PIE(Play As Client, 클라 1개)를 띄워 무기 준비 → 식힘 → 자세 수렴 → N발 사격 → 관찰을 진행하고
	 * 탄퍼짐 지표를 기록한 뒤 PIE를 끝낸다. 비동기: 바로 반환하고, 진행은 GetLastRun으로 본다.
	 * 에셋은 바꾸지 않는다. 대상 맵이 열려 있지 않으면 에디터에서 연다(현재 맵이 dirty면 거부).
	 * @return CSV 절대 경로(끝나면 쓰인다).
	 */
	LYRATUNEREDITOR_API TValueOrError<FString, FString> StartSpreadRun(const FTunerPIERunSpec& Spec);

	/** 마지막 실행(진행 중이면 그 시점까지)의 상태와 결과. */
	LYRATUNEREDITOR_API FTunerPIERunResult GetLastRun();

	/**
	 * 변경 전후 비교 실행 조건: MakeRunSpec + 연사 2회, 연사 사이 대기, 탄착 기록·표시, 화면에 DisplayStatId 값 표시, PIE 창 1600×900.
	 * @param DisplayStatId GetWeaponStats의 StatId(같은 무기의 프로퍼티 경로 스탯, 또는 같은 무기 전투 프로필의 반동 스탯). None이면 표시 안 함.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIERunSpec, FString> MakeComparisonRunSpec(FName WeaponId, int32 ShotCount, bool bAim, FName DisplayStatId);

	/**
	 * 처치 확인 실행 조건: MakeRunSpec(조준, 연사 상한 30발) + 봇 표적, 관찰 1초.
	 * bTwoVolleys면 연사 2회·사이 대기(데미지 변경 승인용)·PIE 창 1600×900.
	 * @param DistanceMeters 2~9.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIERunSpec, FString> MakeKillCheckRunSpec(FName WeaponId, double DistanceMeters, bool bTwoVolleys);

	/**
	 * 점사 확인 실행 조건(v0.7 S5): MakeRunSpec(조준) + 연타(1프레임 누름·1프레임 뗌, 시뮬 탭 가정과 같음).
	 * 무기의 전투 프로필 점사가 꺼져 있으면(BurstCount 0) 오류. SwapAfterShot > 0이면 그 발 뒤 시작 무기로 바꾼다(ShotCount보다 작게).
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerPIERunSpec, FString> MakeBurstRunSpec(FName WeaponId, int32 ShotCount, int32 SwapAfterShot);

	/** 연사 사이에서 대기 중인 실행을 다음 연사로 넘긴다. 대기 중이 아니면 오류. */
	LYRATUNEREDITOR_API TValueOrError<void, FString> ContinueSpreadRun();

	/** InstanceOverrides 검사: 시뮬레이터가 지원하는 프로퍼티이고 값이 0~100인지. */
	LYRATUNEREDITOR_API TValueOrError<void, FString> ValidateInstanceOverrides(const TMap<FString, double>& Overrides);

	/**
	 * delay 버그 재현: 같은 조건(비조준, ShotCount발)으로 에셋 값 그대로 한 번, PIE 무기 인스턴스의
	 * SpreadRecoveryCooldownDelay만 DelaySecs로 바꿔 한 번 쏘고 회복 곡선을 비교한다(CompareDelayRuns).
	 * 비동기: 바로 반환하고, 진행·결과는 GetLastRunStatus(bDelayCheck, DelayCheck)로 본다. 에셋은 바꾸지 않는다.
	 * @param DelaySecs 0~5초. 에셋 값과 달라야 의미가 있다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FString, FString> StartDelayCheck(FName WeaponId, int32 ShotCount, double DelaySecs);
}

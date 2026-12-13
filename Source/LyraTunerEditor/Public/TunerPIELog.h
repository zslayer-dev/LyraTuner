#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

#include "TunerPIELog.generated.h"

/** PIE 클라 월드 한 프레임 끝의 무기 탄퍼짐 디버그 값(무기 Tick 이후). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEFrame
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 Frame = 0;

	/** 클라 월드 시간(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double WorldTime = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double DeltaSecs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Heat = 0.0;

	/** 배율 적용 전 각도(Debug_CurrentSpreadAngle, 도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Angle = 0.0;

	/** Debug_CurrentSpreadAngleMultiplier. 첫 발 정확도(0)는 반영되지 않는다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Multiplier = 0.0;

	/** Angle × Multiplier. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FinalAngle = 0.0;

	/**
	 * 클라 PC 컨트롤 회전(도, -180~180). 프레임 끝 기록은 같은 프레임의 사격 킥과 반동 회복(subsystem 틱,
	 * LevelTick.cpp:1821 TickObjects -> :1906 OnWorldPostActorTick) 뒤, 사격 기록은 그 발의 킥 전 값이다(v0.7 S4).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ControlPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ControlYaw = 0.0;

	/** 컨트롤 회전을 읽었는지(PC를 못 찾으면 false). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bHasControl = false;
};

/**
 * 어빌리티 활성화 1건. 값은 콜백 시점(PreActivate, 탄 발사 직전)의 Debug 값 = 직전 프레임 끝 상태.
 * 같은 프레임에서 발사가 무기 Tick보다 먼저라 이 값이 탄이 실제로 쓴 퍼짐 상태다(내부 조사 노트 "PIE 실측").
 */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEShot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerPIEFrame State;

	/** 어빌리티 클래스 이름. 예: GA_Weapon_Fire_Rifle_Auto_C. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Ability;

	/** 사격 어빌리티인지(이름에 "Weapon_Fire"). ADS·자동 재장전 등은 false. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bIsFire = false;
};

/**
 * 데디 서버의 같은 플레이어 사격 어빌리티 커밋 1건(v0.7 S4, 클라 타깃 데이터 수신 때). 서버 PC 컨트롤 회전 = 클라가 이동 RPC로 보낸 조준.
 * 서버 사격 n의 회전은 클라 사격 n의 킥 전 회전과 같아야 한다(내부 조사 노트 "반동·점사 스파이크" 서버 조준).
 */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEServerShot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 Frame = 0;

	/** 서버 월드 시간(초). 클라 시간과 비교 의미 없음. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double WorldTime = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ControlPitch = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double ControlYaw = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Ability;
};

/** 진행 메모(드라이버 단계, 입력 등). CSV의 INFO 줄. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIENote
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 Frame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Text;
};

/**
 * 탄착점 1개. Lyra 탄착 디버그 점(lyra.Weapon.DrawBulletHitDuration, LyraGameplayAbility_RangedWeapon.cpp:413)을
 * 클라 월드 디버그 라인 배처에서 읽어 기록한다.
 */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEImpact
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 Frame = 0;

	/** 몇 번째 연사인지(1부터). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Volley = 1;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FVector Position = FVector::ZeroVector;

	/** 사격 시작 때 카메라 정면 방향에서 벗어난 각도(도). 카메라를 못 읽었으면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double OffsetDeg = -1.0;
};

/** 연사 1회의 탄착 통계. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEVolleyImpacts
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Volley = 1;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ImpactCount = 0;

	/** 조준 방향에서 벗어난 각도의 평균·최대(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeanOffsetDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxOffsetDeg = 0.0;
};

/**
 * 표적 체력 감소 1건(처치 확인 실행). 서버 표적 ASC의 Health 변경 콜백에서 기록한다.
 * Lyra는 Health를 0~MaxHealth로 자르므로(LyraHealthSet) 마지막 명중의 감소량은 데미지보다 작을 수 있다.
 */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIEDamageHit
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 Frame = 0;

	/** 몇 번째 연사인지(1부터). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Volley = 1;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double HealthBefore = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double HealthAfter = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxHealth = 0.0;
};

/** PIE 1회 기록. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIESpreadLog
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString MapName;

	/** 무기 인스턴스 클래스. 예: B_WeaponInstance_Rifle_C. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString WeaponClass;

	/** 기록 시작 때 읽은 Debug_MinSpreadAngle(회복 판정 기준). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MinSpreadAngle = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEFrame> Frames;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEShot> Shots;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIENote> Notes;

	/** "OK ..." 또는 "FAIL ...". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Result;

	/** 사격 입력을 시작한 프레임. 이보다 앞선 사격 어빌리티 활성화(사람 클릭 등)는 세지 않는다. 0이면 전부. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int64 FireStartFrame = 0;

	/** 탄착점(탄착 기록을 켠 실행만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEImpact> Impacts;

	/** 연사별 사격 입력 시작 프레임(연사를 여러 번 한 실행). 비면 연사 1회. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<int64> VolleyStartFrames;

	/** 표적 체력 감소(처치 확인 실행만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEDamageHit> DamageHits;

	/** 데디 서버 사격 어빌리티 커밋(서버 ASC를 찾은 실행만, 사격만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerPIEServerShot> ServerShots;
};

/** 기록에서 계산한 지표. 시뮬레이터 결과와 같은 정의를 쓴다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerPIESpreadSummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 FireShotCount = 0;

	/** 사격 사이 간격(초). 2발 미만이면 0. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireIntervalMean = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireIntervalMin = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireIntervalMax = 0.0;

	/** 기록된 프레임 dt 평균(초). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FrameDeltaMean = 0.0;

	/** 첫 사격 시점의 배율(정상 상태 조준 배율). 사격이 없으면 0. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FireMultiplier = 0.0;

	/** 사격 시점 최종 각도의 최댓값(도). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxShotFinalAngle = 0.0;

	/** 마지막 사격 이후 각도가 최소 퍼짐으로 돌아온 첫 프레임까지(초). 못 돌아오거나 사격이 없으면 -1. 시뮬레이터 RecoveryTimeSecs와 같은 정의. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double RecoveryTimeSecs = -1.0;
};

namespace LyraTuner::PIE
{
	/** 어빌리티 이름이 사격인지("Weapon_Fire" 포함). */
	LYRATUNEREDITOR_API bool IsFireAbility(const FString& AbilityName);

	/** 지표에 세는 사격인지: 사격 어빌리티이고 FireStartFrame 이후. */
	LYRATUNEREDITOR_API bool IsCountedFire(const FTunerPIESpreadLog& Log, const FTunerPIEShot& Shot);

	/** 지표에 세는 사격 수. */
	LYRATUNEREDITOR_API int32 CountFireShots(const FTunerPIESpreadLog& Log);

	/** 기록에서 지표를 계산한다. */
	LYRATUNEREDITOR_API FTunerPIESpreadSummary Summarize(const FTunerPIESpreadLog& Log);

	/**
	 * 연사 VolleyIndex(0부터)만 잘라낸 기록. 그 연사 시작 프레임부터 다음 연사 시작 전까지의 프레임·사격·탄착과
	 * 전체 메모를 담고 FireStartFrame을 그 연사 시작으로 둔다. VolleyStartFrames가 비었거나 범위 밖이면 원본 그대로.
	 */
	LYRATUNEREDITOR_API FTunerPIESpreadLog SliceVolley(const FTunerPIESpreadLog& Log, int32 VolleyIndex);

	/** 카메라 위치·정면 방향 기준으로 Point가 벗어난 각도(도). */
	LYRATUNEREDITOR_API double ImpactOffsetDeg(const FVector& CameraLocation, const FVector& CameraForward, const FVector& Point);

	/** 연사별 탄착 통계(연사 번호 순). 탄착이 없는 연사는 빠진다. */
	LYRATUNEREDITOR_API TArray<FTunerPIEVolleyImpacts> SummarizeImpacts(const FTunerPIESpreadLog& Log);

	/** 요약 한 줄(로그·리포트용). */
	LYRATUNEREDITOR_API FString FormatSummary(const FTunerPIESpreadLog& Log, const FTunerPIESpreadSummary& Summary);

	/**
	 * CSV로 쓴다. 첫 줄은 "#" 요약 주석, 그다음 헤더 "Kind,Frame,WorldTime,Delta,Heat,Angle,Mult,Final,Pitch,Yaw,Note",
	 * 줄은 프레임 순(같은 프레임은 INFO → S → F → H → D → V), 마지막은 "END,<Result>". H는 탄착(Final 열 = 벗어난 각도, Note = "v<연사> x y z").
	 * D는 표적 체력 감소(Final 열 = 감소량, Note = "v<연사> <이전> <이후> <최대>").
	 * Pitch·Yaw는 클라 컨트롤 회전(S·F, 못 읽었으면 빈칸). V는 서버 사격(WorldTime = 서버 시간, Pitch·Yaw = 서버 PC 회전, Note = 어빌리티).
	 */
	LYRATUNEREDITOR_API TValueOrError<void, FString> WriteCsv(const FTunerPIESpreadLog& Log, const FString& Path);
}

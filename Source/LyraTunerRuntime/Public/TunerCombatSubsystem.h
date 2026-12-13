#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Tickable.h"
#include "GameplayAbilitySpecHandle.h"
#include "GameplayTagContainer.h"
#include "TunerBurstGate.h"
#include "TunerCombatResolver.h"
#include "TunerRecoilModel.h"

#include "TunerCombatSubsystem.generated.h"

class UAbilitySystemComponent;
class UGameplayAbility;
class UTunerCombatProfile;
struct FAbilityEndedData;

/**
 * v0.7 전투 부품 적용(Lyra 원본 무수정). 로컬 플레이어 폰의 ASC 커밋 콜백에서 Lyra 원거리 GA 발사를 받아
 * 무기 인스턴스 클래스의 UTunerCombatProfile로 반동(FTunerRecoilModel)을 컨트롤 회전에 더하고, 틱마다 회복한다.
 * 프로필 값은 커밋마다 다시 읽는다(승인 적용값은 다음 발부터).
 * 클라 로컬만(데디 서버엔 LocalPlayer가 없음). 조준은 이동 RPC로 서버에 간다(내부 조사 노트 "반동·점사 스파이크").
 * 점사(S5): FTunerBurstGate 상태 전이대로 N발까지 다음 틱 TryActivateAbility로 재활성화하고, N발째 커밋에서
 * 그 어빌리티의 AssetTags를 BlockAbilitiesWithTags로 막는다. 무기 교체(어빌리티 취소·스펙 사라짐·소스 바뀜)·탄 부족(재활성화 실패)·
 * 사망(Unbind)이면 초기화하고 막은 태그를 푼다. 점사도 클라 로컬만(서버 검증 없음).
 * 초기화 이유: unbind / swap / ability-gone / cancelled / activate-failed / disabled.
 * 콘솔 변수: lyratuner.Combat.Enable(기본 1), lyratuner.Combat.Log(기본 0, 발별 회전 로그).
 */
/** 점사 기록 종류(PIE 검증용). */
enum class ETunerBurstEventType : uint8
{
	Shot,
	Block,
	Unblock,
	Reset,
};

/** 점사 기록 한 줄(PIE 검증용, 클라 월드 시간). */
struct FTunerBurstEvent
{
	ETunerBurstEventType Type = ETunerBurstEventType::Shot;
	double Time = 0.0;
	/** Shot: 점사 안 발 번호(1부터). */
	int32 ShotInBurst = 0;
	/** Unblock·Reset 직후 막은 태그가 아직 막혀 있는지(true면 잔류). */
	bool bResidue = false;
	/** Reset 이유(swap / ability-gone / cancelled / activate-failed / disabled / unbind). */
	FString Reason;
};

UCLASS()
class LYRATUNERRUNTIME_API UTunerCombatSubsystem : public ULocalPlayerSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	UTunerCombatSubsystem();

	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override;
	virtual ETickableTickType GetTickableTickType() const override;
	virtual bool IsTickable() const override;

	/** Lyra 원거리 GA 기준 클래스 경로(LyraGameplayAbility_RangedWeapon.h). */
	static constexpr const TCHAR* RangedAbilityClassPath = TEXT("/Script/LyraGame.LyraGameplayAbility_RangedWeapon");
	/** 프로필을 찾는 경로(AssetRegistry). */
	static constexpr const TCHAR* ProfileRootPath = TEXT("/LyraTuner");

	/** 점사 기록 상한. 넘으면 더 쌓지 않는다(경고 1회). */
	static constexpr int32 MaxBurstEvents = 4096;

	/** 점사 기록(PIE 검증 드라이버가 켜고 읽는다). 기본 꺼짐: 일반 플레이에서는 쌓지 않는다(cl-review CL141 R2). */
	const TArray<FTunerBurstEvent>& GetBurstEvents() const { return BurstEvents; }
	void ClearBurstEvents() { BurstEvents.Reset(); bWarnedBurstEventsFull = false; }
	void SetBurstRecording(bool bEnable) { bRecordBurstEvents = bEnable; }
	bool IsBurstRecording() const { return bRecordBurstEvents; }

private:
	void Bind(UAbilitySystemComponent* ASC);
	void Unbind();
	void LoadProfiles();
	void OnAbilityCommitted(UGameplayAbility* Ability);
	/** 발사 어빌리티 끝. 취소로 끝나면(무기 교체 등) 재활성화하지 않고 초기화한다. */
	void OnAbilityEnded(const FAbilityEndedData& Data);
	/** 점사 커밋 처리(반동 뒤). */
	void HandleBurstCommit(UGameplayAbility* Ability, const UTunerCombatProfile& Profile, double Now);
	/** 매 틱 점사: 교체 감지, 예약된 재활성화, 쿨다운 해제. */
	void TickBurst(UAbilitySystemComponent& ASC, double Now);
	/** 게이트 초기화 + 막았던 태그 해제. */
	void ResetBurst(const TCHAR* Reason, double Now);
	/** 게이트가 시킨 Block/Unblock을 ASC에 적용한다. */
	void ApplyBurstAction(ETunerBurstAction Action, double Now);
	void AddBurstEvent(ETunerBurstEventType Type, double Now, const TCHAR* Reason = TEXT(""));
	void AddControlRotation(const FVector2D& PitchYaw);

	TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
	FDelegateHandle CommittedHandle;
	FDelegateHandle EndedHandle;

	FTunerClassLookup RangedAbilityClass;
	FTunerCombatResolver Resolver;
	/** 로드한 프로필을 GC에서 지킨다. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTunerCombatProfile>> LoadedProfiles;

	/** 마지막으로 쏜 무기의 프로필과 반동 상태. ActiveParams는 커밋마다 프로필에서 다시 읽고, 회복은 그 값으로 한다. */
	TWeakObjectPtr<const UTunerCombatProfile> ActiveProfile;
	FTunerRecoilParams ActiveParams;
	/** 값이 잘못돼 이미 경고한 프로필(경로). 경고는 프로필마다 1회. */
	TSet<FString> WarnedInvalidProfiles;
	FTunerRecoilState RecoilState;
	int32 ShotCount = 0;

	/** 점사 상태. BurstParams는 커밋마다 프로필에서 다시 읽는다. */
	FTunerBurstGate BurstGate;
	FTunerBurstParams BurstParams;
	/** 점사 중인 어빌리티 스펙과 무기(소스 객체). */
	FGameplayAbilitySpecHandle BurstSpec;
	TWeakObjectPtr<const UObject> BurstSource;
	/** 막은 태그(Unblock 때 같은 컨테이너로 푼다). */
	FGameplayTagContainer BurstBlockedTags;
	/** 어빌리티가 끝나 다음 틱에 다시 활성화할 차례. */
	bool bBurstReactivatePending = false;
	TArray<FTunerBurstEvent> BurstEvents;
	bool bRecordBurstEvents = false;
	bool bWarnedBurstEventsFull = false;
};

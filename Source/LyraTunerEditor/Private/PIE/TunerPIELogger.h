#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "TunerPIELog.h"

class APlayerController;
class UAbilitySystemComponent;
class UGameplayAbility;
class UWorld;

namespace LyraTuner::PIE
{
	/** 무기 인스턴스의 현재 Debug 값(무기 Tick 끝에서 갱신, LyraRangedWeaponInstance.cpp:73-85). 실패하면 unset. */
	TOptional<FTunerPIEFrame> ReadWeaponState(const UObject* Weapon);

	/**
	 * PIE 클라 월드의 탄퍼짐 지표 로거. Start 이후 매 프레임 끝(OnWorldPostActorTick)과
	 * 어빌리티 활성화(ASC AbilityActivatedCallbacks)를 기록한다. 게임 스레드 전용.
	 */
	class FTunerPIELogger
	{
	public:
		~FTunerPIELogger();

		/** 기록을 시작한다. 이미 기록 중이면 무시. */
		void Start(UWorld* ClientWorld, UObject* Weapon, UAbilitySystemComponent* ASC);

		/**
		 * 데디 서버의 같은 플레이어 ASC 사격 커밋도 기록한다(서버 PC 컨트롤 회전, v0.7 S4). Start 뒤에 부른다.
		 * 서버를 못 찾으면 부르지 않으면 된다(서버 열만 빔).
		 */
		void StartServer(UAbilitySystemComponent* ServerASC, APlayerController* ServerPC);

		/** 기록을 멈추고 결과를 남긴다. 델리게이트를 해제한다. */
		void Stop(const FString& Result);

		/** 진행 메모. 기록 시작 전에도 남길 수 있다. */
		void AddNote(const FString& Text);

		/** 지금 프레임부터 사격을 센다(FTunerPIESpreadLog::FireStartFrame). */
		void MarkFireStart() { Log.FireStartFrame = static_cast<int64>(GFrameCounter); }

		/**
		 * 연사 시작을 기록한다. 첫 연사면 FireStartFrame도 지금 프레임으로 둔다(이전 활성화는 세지 않음).
		 * @return 이번 연사 번호(1부터).
		 */
		int32 MarkVolleyStart()
		{
			const int64 Frame = static_cast<int64>(GFrameCounter);
			if (Log.VolleyStartFrames.IsEmpty())
			{
				Log.FireStartFrame = Frame;
			}
			Log.VolleyStartFrames.Add(Frame);
			return Log.VolleyStartFrames.Num();
		}

		void AddImpact(const FTunerPIEImpact& Impact) { Log.Impacts.Add(Impact); }

		void AddDamageHit(const FTunerPIEDamageHit& Hit) { Log.DamageHits.Add(Hit); }

		/** 무기 인스턴스가 바뀌었을 때(BP 재컴파일로 재인스턴싱) 새 인스턴스를 읽도록 바꾼다. */
		void RebindWeapon(UObject* NewWeapon) { Weapon = NewWeapon; }

		bool IsRecording() const { return bRecording; }
		const FTunerPIESpreadLog& GetLog() const { return Log; }

	private:
		void OnWorldPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
		void OnAbilityActivated(UGameplayAbility* Ability);
		void OnServerAbilityCommitted(UGameplayAbility* Ability);
		/** 클라 PC 컨트롤 회전을 프레임 기록에 넣는다. */
		void FillControl(FTunerPIEFrame& Frame) const;

		FTunerPIESpreadLog Log;
		bool bRecording = false;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UObject> Weapon;
		TWeakObjectPtr<UAbilitySystemComponent> ASC;
		TWeakObjectPtr<APlayerController> ClientPC;
		TWeakObjectPtr<UAbilitySystemComponent> ServerASC;
		TWeakObjectPtr<APlayerController> ServerPC;
		FDelegateHandle PostTickHandle;
		FDelegateHandle AbilityHandle;
		FDelegateHandle ServerAbilityHandle;
	};
}

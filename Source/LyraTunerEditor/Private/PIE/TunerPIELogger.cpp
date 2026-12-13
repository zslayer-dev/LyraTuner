#include "TunerPIELogger.h"

#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "TunerReflection.h"

namespace LyraTuner::PIE
{
	TOptional<FTunerPIEFrame> ReadWeaponState(const UObject* Weapon)
	{
		if (!IsValid(Weapon))
		{
			return {};
		}
		const TValueOrError<double, FString> Heat = Reflection::ReadNumber(Weapon, TEXT("Debug_CurrentHeat"));
		const TValueOrError<double, FString> Angle = Reflection::ReadNumber(Weapon, TEXT("Debug_CurrentSpreadAngle"));
		const TValueOrError<double, FString> Mult = Reflection::ReadNumber(Weapon, TEXT("Debug_CurrentSpreadAngleMultiplier"));
		if (Heat.HasError() || Angle.HasError() || Mult.HasError())
		{
			return {};
		}
		FTunerPIEFrame F;
		F.Frame = static_cast<int64>(GFrameCounter);
		F.Heat = Heat.GetValue();
		F.Angle = Angle.GetValue();
		F.Multiplier = Mult.GetValue();
		F.FinalAngle = F.Angle * F.Multiplier;
		return F;
	}

	FTunerPIELogger::~FTunerPIELogger()
	{
		if (bRecording)
		{
			Stop(TEXT("FAIL logger destroyed"));
		}
	}

	void FTunerPIELogger::Start(UWorld* InWorld, UObject* InWeapon, UAbilitySystemComponent* InASC)
	{
		if (bRecording || !InWorld || !InWeapon || !InASC)
		{
			return;
		}
		World = InWorld;
		Weapon = InWeapon;
		ASC = InASC;
		Log.MapName = InWorld->GetMapName();
		Log.WeaponClass = InWeapon->GetClass()->GetName();
		ClientPC = InWorld->GetFirstPlayerController();
		const TValueOrError<double, FString> MinSpread = Reflection::ReadNumber(InWeapon, TEXT("Debug_MinSpreadAngle"));
		Log.MinSpreadAngle = MinSpread.HasValue() ? MinSpread.GetValue() : 0.0;

		PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FTunerPIELogger::OnWorldPostActorTick);
		AbilityHandle = InASC->AbilityActivatedCallbacks.AddRaw(this, &FTunerPIELogger::OnAbilityActivated);
		bRecording = true;
		AddNote(FString::Printf(TEXT("record start weapon %s min spread %.4f"), *Log.WeaponClass, Log.MinSpreadAngle));
	}

	void FTunerPIELogger::StartServer(UAbilitySystemComponent* InServerASC, APlayerController* InServerPC)
	{
		if (!bRecording || !InServerASC || !InServerPC || ServerASC.IsValid())
		{
			return;
		}
		ServerASC = InServerASC;
		ServerPC = InServerPC;
		// 활성화가 아니라 커밋: 서버 원거리 GA 커밋은 클라 타깃 데이터를 받은 때(LyraGameplayAbility_RangedWeapon.cpp:531).
		// 활성화 시점은 ServerMove와 순서가 갈려 2/10발이 다음 발 회전을 읽었음(S4 첫 PIE, run_20261210_165435).
		ServerAbilityHandle = InServerASC->AbilityCommittedCallbacks.AddRaw(this, &FTunerPIELogger::OnServerAbilityCommitted);
		AddNote(FString::Printf(TEXT("server record start asc %s pc %s"), *InServerASC->GetName(), *InServerPC->GetName()));
	}

	void FTunerPIELogger::Stop(const FString& Result)
	{
		if (!bRecording)
		{
			Log.Result = Result;
			return;
		}
		FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
		if (UAbilitySystemComponent* Comp = ASC.Get())
		{
			Comp->AbilityActivatedCallbacks.Remove(AbilityHandle);
		}
		if (UAbilitySystemComponent* Comp = ServerASC.Get())
		{
			Comp->AbilityCommittedCallbacks.Remove(ServerAbilityHandle);
		}
		ServerASC.Reset();
		bRecording = false;
		Log.Result = Result;
		AddNote(FString::Printf(TEXT("record stop %s"), *Result));
	}

	void FTunerPIELogger::AddNote(const FString& Text)
	{
		Log.Notes.Add({ static_cast<int64>(GFrameCounter), Text });
	}

	/** 클라 월드의 모든 액터 틱이 끝난 뒤 = 같은 프레임의 사격(PC 틱)과 무기 Tick 이후. */
	void FTunerPIELogger::OnWorldPostActorTick(UWorld* InWorld, ELevelTick /*TickType*/, float DeltaSeconds)
	{
		if (!bRecording || InWorld != World.Get())
		{
			return;
		}
		if (TOptional<FTunerPIEFrame> State = ReadWeaponState(Weapon.Get()))
		{
			State->WorldTime = InWorld->GetTimeSeconds();
			State->DeltaSecs = DeltaSeconds;
			FillControl(*State);
			Log.Frames.Add(*State);
		}
	}

	/** PreActivate 안에서 불린다. ActivateAbility(탄 발사)보다 먼저다(GameplayAbility.cpp:997, 1023). */
	void FTunerPIELogger::OnAbilityActivated(UGameplayAbility* Ability)
	{
		if (!bRecording)
		{
			return;
		}
		TOptional<FTunerPIEFrame> State = ReadWeaponState(Weapon.Get());
		if (!State)
		{
			return;
		}
		const UWorld* W = World.Get();
		State->WorldTime = W ? W->GetTimeSeconds() : 0.0;
		// 커밋(킥)은 활성화 뒤라 이 회전은 이 발의 킥 전 값이다.
		FillControl(*State);
		FTunerPIEShot& Shot = Log.Shots.AddDefaulted_GetRef();
		Shot.State = *State;
		Shot.Ability = Ability ? Ability->GetClass()->GetName() : FString(TEXT("null"));
		Shot.bIsFire = IsFireAbility(Shot.Ability);
	}

	void FTunerPIELogger::FillControl(FTunerPIEFrame& Frame) const
	{
		if (const APlayerController* Controller = ClientPC.Get())
		{
			const FRotator Rot = Controller->GetControlRotation();
			Frame.ControlPitch = FRotator::NormalizeAxis(Rot.Pitch);
			Frame.ControlYaw = FRotator::NormalizeAxis(Rot.Yaw);
			Frame.bHasControl = true;
		}
	}

	/** 서버 ASC 커밋(클라 타깃 데이터 수신 때). 서버 PC 회전 = 클라가 이동 RPC로 보낸 조준. */
	void FTunerPIELogger::OnServerAbilityCommitted(UGameplayAbility* Ability)
	{
		const FString Name = Ability ? Ability->GetClass()->GetName() : FString(TEXT("null"));
		const APlayerController* Controller = ServerPC.Get();
		if (!bRecording || !Controller || !IsFireAbility(Name))
		{
			return;
		}
		FTunerPIEServerShot& Shot = Log.ServerShots.AddDefaulted_GetRef();
		Shot.Frame = static_cast<int64>(GFrameCounter);
		const UWorld* ServerWorld = Controller->GetWorld();
		Shot.WorldTime = ServerWorld ? ServerWorld->GetTimeSeconds() : 0.0;
		const FRotator Rot = Controller->GetControlRotation();
		Shot.ControlPitch = FRotator::NormalizeAxis(Rot.Pitch);
		Shot.ControlYaw = FRotator::NormalizeAxis(Rot.Yaw);
		Shot.Ability = Name;
	}
}

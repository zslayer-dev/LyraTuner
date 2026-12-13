#include "TunerCombatSubsystem.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Abilities/GameplayAbility.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "LyraTunerRuntimeLog.h"
#include "TunerCombatProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerCombatSubsystem)

namespace LyraTunerCombatCVars
{
	static TAutoConsoleVariable<int32> CVarEnable(
		TEXT("lyratuner.Combat.Enable"), 1,
		TEXT("LyraTuner v0.7: 0이면 전투 부품(반동·점사)을 적용하지 않는다."));
	static TAutoConsoleVariable<int32> CVarLog(
		TEXT("lyratuner.Combat.Log"), 0,
		TEXT("LyraTuner v0.7: 1이면 발마다 프로필·킥·컨트롤 회전(pitch, yaw)을 로그로 남긴다(PIE 검증용)."));
}

UTunerCombatSubsystem::UTunerCombatSubsystem()
	: RangedAbilityClass(RangedAbilityClassPath)
{
}

void UTunerCombatSubsystem::Deinitialize()
{
	Unbind();
	Super::Deinitialize();
}

TStatId UTunerCombatSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTunerCombatSubsystem, STATGROUP_Tickables);
}

UWorld* UTunerCombatSubsystem::GetTickableGameObjectWorld() const
{
	const ULocalPlayer* LocalPlayer = GetLocalPlayer();
	return LocalPlayer ? LocalPlayer->GetWorld() : nullptr;
}

ETickableTickType UTunerCombatSubsystem::GetTickableTickType() const
{
	// CDO는 틱 목록에 넣지 않는다
	return HasAnyFlags(RF_ClassDefaultObject) ? ETickableTickType::Never : ETickableTickType::Conditional;
}

bool UTunerCombatSubsystem::IsTickable() const
{
	return !HasAnyFlags(RF_ClassDefaultObject) && GetLocalPlayer() != nullptr;
}

void UTunerCombatSubsystem::Tick(float DeltaTime)
{
	if (LyraTunerCombatCVars::CVarEnable.GetValueOnGameThread() == 0)
	{
		if (BoundASC.IsValid())
		{
			Unbind();
		}
		return;
	}

	// 로컬 폰의 ASC가 바뀌면(리스폰·PIE 재시작) 다시 묶는다
	const ULocalPlayer* LocalPlayer = GetLocalPlayer();
	const APlayerController* PC = LocalPlayer ? LocalPlayer->PlayerController.Get() : nullptr;
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	UAbilitySystemComponent* ASC = Pawn ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn) : nullptr;
	if (ASC != BoundASC.Get())
	{
		Unbind();
		if (ASC)
		{
			Bind(ASC);
		}
	}
	if (!ASC)
	{
		return;
	}

	const UWorld* World = GetTickableGameObjectWorld();
	if (!World)
	{
		return;
	}

	// 점사 재활성화(커밋 = 킥)를 회복보다 먼저 한다(v0.7 S6.5).
	// 입력으로 쏜 발은 PlayerController 틱에서 이 틱보다 먼저 킥되므로 발사 프레임엔 회복이 없다(LastShotTime = 지금).
	// 회복을 먼저 하면 점사 2발째부터 발사 프레임에 회복이 1프레임 더 들어가 시뮬(발사 -> 회복)과 어긋났다.
	TickBurst(*ASC, World->GetTimeSeconds());

	// 회복
	if (ActiveProfile.IsValid())
	{
		const FVector2D Delta = FTunerRecoilModel::Recover(ActiveParams, RecoilState, World->GetTimeSeconds(), DeltaTime);
		if (!Delta.IsZero())
		{
			AddControlRotation(Delta);
		}
	}
}

void UTunerCombatSubsystem::Bind(UAbilitySystemComponent* ASC)
{
	BoundASC = ASC;
	CommittedHandle = ASC->AbilityCommittedCallbacks.AddUObject(this, &ThisClass::OnAbilityCommitted);
	EndedHandle = ASC->OnAbilityEnded.AddUObject(this, &ThisClass::OnAbilityEnded);
	LoadProfiles();
	UE_LOG(LogLyraTunerRuntime, Log, TEXT("[Combat] bound ASC %s (owner %s), profiles %d"),
		*ASC->GetName(), *GetNameSafe(ASC->GetOwner()), Resolver.NumProfiles());
}

void UTunerCombatSubsystem::Unbind()
{
	// 사망·리스폰: Lyra ASC는 PlayerState에 있어 남으므로 막은 태그를 먼저 푼다
	if (BurstGate.IsActive() || BurstGate.bBlocked)
	{
		const UWorld* World = GetTickableGameObjectWorld();
		ResetBurst(TEXT("unbind"), World ? World->GetTimeSeconds() : 0.0);
	}
	if (UAbilitySystemComponent* ASC = BoundASC.Get())
	{
		ASC->AbilityCommittedCallbacks.Remove(CommittedHandle);
		ASC->OnAbilityEnded.Remove(EndedHandle);
	}
	BoundASC.Reset();
	CommittedHandle.Reset();
	EndedHandle.Reset();
	ActiveProfile.Reset();
	RecoilState = FTunerRecoilState();
	ShotCount = 0;
}

void UTunerCombatSubsystem::LoadProfiles()
{
	LoadedProfiles.Reset();
	IAssetRegistry* Registry = IAssetRegistry::Get();
	if (!Registry)
	{
		UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] AssetRegistry 없음 -> 프로필 0"));
		Resolver.SetProfiles({});
		return;
	}
	TArray<FAssetData> Assets;
	Registry->GetAssetsByClass(UTunerCombatProfile::StaticClass()->GetClassPathName(), Assets);
	const FString Root = FString(ProfileRootPath) + TEXT("/");
	TArray<const UTunerCombatProfile*> Profiles;
	for (const FAssetData& Asset : Assets)
	{
		if (!Asset.PackageName.ToString().StartsWith(Root))
		{
			continue;
		}
		if (UTunerCombatProfile* Profile = Cast<UTunerCombatProfile>(Asset.GetAsset()))
		{
			LoadedProfiles.Add(Profile);
			Profiles.Add(Profile);
		}
	}
	Resolver.SetProfiles(Profiles);
}

void UTunerCombatSubsystem::OnAbilityCommitted(UGameplayAbility* Ability)
{
	if (!Ability)
	{
		return;
	}
	const UObject* Source = Ability->GetCurrentSourceObject();
	const UTunerCombatProfile* Profile = Resolver.Resolve(Ability->GetClass(), RangedAbilityClass.Get(), Source ? Source->GetClass() : nullptr);
	if (!Profile)
	{
		return;
	}

	const UWorld* World = GetTickableGameObjectWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	// 커밋마다 프로필 값을 다시 읽는다(R1: 같은 PIE에서 승인 적용값이 다음 발부터 반영). 회복은 마지막 발 때 읽은 값으로 한다
	const bool bSameProfile = ActiveProfile.Get() == Profile;
	FString RefreshError;
	const ETunerParamRefresh Refresh = TunerRefreshRecoilParams(*Profile, bSameProfile, ActiveParams, RefreshError);
	if (Refresh != ETunerParamRefresh::Updated)
	{
		const FString Path = Profile->GetPathName();
		if (!WarnedInvalidProfiles.Contains(Path))
		{
			WarnedInvalidProfiles.Add(Path);
			UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] 프로필 값이 잘못됨(%s): %s -> %s"), *Path, *RefreshError,
				Refresh == ETunerParamRefresh::KeptPrevious ? TEXT("마지막 정상 값 유지") : TEXT("이 발 반동 없음"));
		}
		if (Refresh == ETunerParamRefresh::Rejected)
		{
			return;
		}
	}
	if (!bSameProfile)
	{
		// 무기가 바뀌면 다음 발은 첫 발. 남은 누적은 새 프로필의 회복 값으로 되돌린다
		ActiveProfile = Profile;
		RecoilState.ShotIndex = 0;
	}

	const int32 ShotIndex = RecoilState.ShotIndex;
	const FVector2D Kick = FTunerRecoilModel::ApplyShot(ActiveParams, RecoilState, Now);
	AddControlRotation(Kick);
	++ShotCount;

	HandleBurstCommit(Ability, *Profile, Now);

	if (LyraTunerCombatCVars::CVarLog.GetValueOnGameThread() != 0)
	{
		const ULocalPlayer* LocalPlayer = GetLocalPlayer();
		const APlayerController* PC = LocalPlayer ? LocalPlayer->PlayerController.Get() : nullptr;
		const FRotator Rot = PC ? PC->GetControlRotation() : FRotator::ZeroRotator;
		UE_LOG(LogLyraTunerRuntime, Log, TEXT("[Combat] shot #%d %s idx=%d t=%.4f kick pitch %.4f yaw %.4f -> pitch %.4f yaw %.4f accum %.4f %.4f"),
			ShotCount, *Profile->GetName(), ShotIndex, Now, Kick.X, Kick.Y,
			FRotator::NormalizeAxis(Rot.Pitch), FRotator::NormalizeAxis(Rot.Yaw), RecoilState.AccumPitch, RecoilState.AccumYaw);
	}
}

void UTunerCombatSubsystem::AddControlRotation(const FVector2D& PitchYaw)
{
	const ULocalPlayer* LocalPlayer = GetLocalPlayer();
	APlayerController* PC = LocalPlayer ? LocalPlayer->PlayerController.Get() : nullptr;
	if (!PC)
	{
		return;
	}
	FRotator Rot = PC->GetControlRotation();
	Rot.Pitch += PitchYaw.X;
	Rot.Yaw += PitchYaw.Y;
	PC->SetControlRotation(Rot);
}

void UTunerCombatSubsystem::HandleBurstCommit(UGameplayAbility* Ability, const UTunerCombatProfile& Profile, double Now)
{
	// 점사 값도 커밋마다 다시 읽는다. 잘못된 값이면 점사 끔(경고는 프로필마다 1회)
	FTunerBurstParams Fresh = Profile.ToBurstParams();
	FString Error;
	if (!FTunerRecoilModel::ValidateBurst(Fresh.BurstCount, Fresh.BurstCooldown, Error))
	{
		const FString Key = Profile.GetPathName() + TEXT("#burst");
		if (!WarnedInvalidProfiles.Contains(Key))
		{
			WarnedInvalidProfiles.Add(Key);
			UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] 점사 값이 잘못됨(%s): %s -> 점사 끔"), *Profile.GetPathName(), *Error);
		}
		Fresh = FTunerBurstParams();
	}
	BurstParams = Fresh;

	const UObject* Source = Ability->GetCurrentSourceObject();
	if (BurstGate.IsActive() && BurstSource.Get() != Source)
	{
		// 점사 중에 다른 무기로 쐈다(교체 뒤 틱보다 커밋이 먼저 온 경우)
		ResetBurst(TEXT("swap"), Now);
	}
	if (!BurstParams.IsEnabled() && !BurstGate.IsActive() && !BurstGate.bBlocked)
	{
		// 점사 아닌 발도 기록한다(초기화 뒤 "다음 사격 가능" 증거, 점사 안 발 번호 0)
		AddBurstEvent(ETunerBurstEventType::Shot, Now);
		return;
	}

	const ETunerBurstAction Action = BurstGate.OnCommit(BurstParams, Now);
	if (BurstGate.IsActive())
	{
		BurstSpec = Ability->GetCurrentAbilitySpecHandle();
		BurstSource = Source;
	}
	AddBurstEvent(ETunerBurstEventType::Shot, Now);
	if (Action == ETunerBurstAction::Block)
	{
		BurstBlockedTags = Ability->GetAssetTags();
	}
	ApplyBurstAction(Action, Now);
	if (Action == ETunerBurstAction::Unblock)
	{
		// 점사가 꺼져(값 변경) 진행 중 점사를 Reset한 경우
		AddBurstEvent(ETunerBurstEventType::Reset, Now, TEXT("disabled"));
	}
}

void UTunerCombatSubsystem::OnAbilityEnded(const FAbilityEndedData& Data)
{
	if (!BurstGate.IsActive() || Data.AbilitySpecHandle != BurstSpec)
	{
		return;
	}
	if (Data.bWasCancelled)
	{
		// 무기 교체 등으로 취소됨: 클라에 스펙이 아직 남아 있어도 다시 쏘지 않는다(PIE run_20261211_124008에서 교체 뒤 1발 더 나감)
		const UWorld* World = GetTickableGameObjectWorld();
		ResetBurst(TEXT("cancelled"), World ? World->GetTimeSeconds() : 0.0);
		return;
	}
	if (BurstGate.OnAbilityEnded(BurstParams) == ETunerBurstAction::Reactivate)
	{
		// 끝 콜백 안에서 바로 활성화하지 않고 다음 틱에(S1 스파이크와 같음)
		bBurstReactivatePending = true;
	}
}

void UTunerCombatSubsystem::TickBurst(UAbilitySystemComponent& ASC, double Now)
{
	if (!BurstGate.IsActive() && !BurstGate.bBlocked)
	{
		bBurstReactivatePending = false;
		return;
	}

	// 무기 교체: 어빌리티 스펙이 사라지거나 다른 무기를 가리키면 초기화
	const FGameplayAbilitySpec* Spec = ASC.FindAbilitySpecFromHandle(BurstSpec, EConsiderPending::None);
	if (!Spec || Spec->PendingRemove || Spec->SourceObject.Get() != BurstSource.Get())
	{
		ResetBurst(Spec ? TEXT("swap") : TEXT("ability-gone"), Now);
		return;
	}

	if (bBurstReactivatePending)
	{
		bBurstReactivatePending = false;
		// Lyra가 같은 프레임에 이미 다시 활성화했으면(누르고 있을 때) 건너뜀
		if (!Spec->IsActive() && !ASC.TryActivateAbility(BurstSpec))
		{
			// 탄 부족 등으로 활성화 실패
			ResetBurst(TEXT("activate-failed"), Now);
			return;
		}
	}

	// 재활성화로 배열이 바뀌었을 수 있어 다시 찾는다
	Spec = ASC.FindAbilitySpecFromHandle(BurstSpec, EConsiderPending::None);
	const bool bPressed = Spec && Spec->InputPressed;
	const ETunerBurstAction Action = BurstGate.OnTick(BurstParams, Now, bPressed);
	ApplyBurstAction(Action, Now);
}

void UTunerCombatSubsystem::ResetBurst(const TCHAR* Reason, double Now)
{
	const ETunerBurstAction Action = BurstGate.Reset();
	bBurstReactivatePending = false;
	ApplyBurstAction(Action, Now);
	AddBurstEvent(ETunerBurstEventType::Reset, Now, Reason);
	BurstSpec = FGameplayAbilitySpecHandle();
	BurstSource.Reset();
}

void UTunerCombatSubsystem::ApplyBurstAction(ETunerBurstAction Action, double Now)
{
	UAbilitySystemComponent* ASC = BoundASC.Get();
	if (!ASC)
	{
		return;
	}
	if (Action == ETunerBurstAction::Block)
	{
		ASC->BlockAbilitiesWithTags(BurstBlockedTags);
		AddBurstEvent(ETunerBurstEventType::Block, Now);
	}
	else if (Action == ETunerBurstAction::Unblock)
	{
		ASC->UnBlockAbilitiesWithTags(BurstBlockedTags);
		AddBurstEvent(ETunerBurstEventType::Unblock, Now);
	}
}

void UTunerCombatSubsystem::AddBurstEvent(ETunerBurstEventType Type, double Now, const TCHAR* Reason)
{
	// 기록은 PIE 검증 중에만 쌓고 상한을 둔다. 로그(아래)는 기록과 상관없이 남긴다
	FTunerBurstEvent Event;
	Event.Type = Type;
	Event.Time = Now;
	Event.ShotInBurst = BurstGate.ShotsInBurst;
	Event.Reason = Reason;
	const UAbilitySystemComponent* ASC = BoundASC.Get();
	if ((Type == ETunerBurstEventType::Unblock || Type == ETunerBurstEventType::Reset) && ASC && !BurstBlockedTags.IsEmpty())
	{
		Event.bResidue = ASC->AreAbilityTagsBlocked(BurstBlockedTags);
	}

	if (bRecordBurstEvents)
	{
		if (BurstEvents.Num() < MaxBurstEvents)
		{
			BurstEvents.Add(Event);
		}
		else if (!bWarnedBurstEventsFull)
		{
			bWarnedBurstEventsFull = true;
			UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] 점사 기록이 상한 %d개에 도달 -> 더 기록하지 않음"), MaxBurstEvents);
		}
	}

	static const TCHAR* Names[] = { TEXT("shot"), TEXT("block"), TEXT("unblock"), TEXT("reset") };
	// 초기화는 드물어 항상 남긴다(PIE 증거: 잔류 0·다음 사격 가능). 나머지는 Log 변수가 켜졌을 때만
	if (Type == ETunerBurstEventType::Reset || LyraTunerCombatCVars::CVarLog.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogLyraTunerRuntime, Log, TEXT("[Combat] burst %s t=%.4f shotInBurst=%d %s blockedResidue=%d"),
			Names[static_cast<uint8>(Type)], Now, Event.ShotInBurst, Reason, Event.bResidue ? 1 : 0);
	}
}

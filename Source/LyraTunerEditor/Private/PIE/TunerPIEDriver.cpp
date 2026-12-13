#include "TunerPIEDriver.h"

#include "Abilities/GameplayAbility.h"
#include "Algo/Count.h"
#include "Misc/App.h"
#include "AssetCompilingManager.h"
#include "Editor/EditorPerformanceSettings.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectGlobals.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Engine/HitResult.h"
#include "InputAction.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "TunerPIELogger.h"
#include "TunerCombatProfile.h"
#include "TunerCombatSubsystem.h"
#include "TunerPIEBurstCompare.h"
#include "TunerRecoilSimInternal.h"
#include "TunerPIERecoilCompare.h"
#include "TunerRecoilSim.h"
#include "TunerReflection.h"
#include "TunerSpreadSim.h"
#include "Components/LineBatchComponent.h"
#include "DrawDebugHelpers.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "HAL/IConsoleManager.h"
#include "TunerPIELive.h"
#include "TunerStatDesc.h"
#include "TunerStatRegistry.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "AIController.h"
#include "AttributeSet.h"
#include "BrainComponent.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerStart.h"
#include "GameplayEffectTypes.h"
#include "TunerDamageModel.h"
#include "TunerPIEKill.h"
#include "TunerStatOps.h"

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerPIEDriver, Log, All);

namespace LyraTuner::PIE
{
namespace DriverDetail
{
	// LyraGame에 링크하지 않으므로 클래스·에셋은 경로로 찾는다.
	const TCHAR* const RangedWeaponClassPath = TEXT("/Script/LyraGame.LyraRangedWeaponInstance");
	const TCHAR* const AdsActionPath = TEXT("/ShooterCore/Input/Actions/IA_ADS.IA_ADS");
	const TCHAR* const FireAutoActionPath = TEXT("/Game/Input/Actions/IA_Weapon_Fire_Auto.IA_Weapon_Fire_Auto");
	const TCHAR* const FireActionPath = TEXT("/Game/Input/Actions/IA_Weapon_Fire.IA_Weapon_Fire");

	constexpr double SettleSecs = 1.5;        // 무기를 찾은 뒤 최소 대기
	constexpr double SettleMaxSecs = 8.0;     // heat가 최소로 식을 때까지 대기 상한
	constexpr double AimMaxSecs = 4.0;        // 자세(조준·정지) 배율 수렴 대기 상한
	constexpr int32 AimStableFrames = 30;     // 배율 변화가 없는 프레임 수
	constexpr double FireMaxSecs = 20.0;      // N발이 안 나올 때 사격 단계 상한(게임 시간)
	constexpr double WallTimeoutSecs = 300.0; // 실제 시간 상한(고정 타임스텝이면 게임보다 느리게 흐름)
	constexpr double HoldMaxWallSecs = 900.0; // 연사 사이 대기 상한(실제 시간)
	constexpr double LoadingWaitMaxWallSecs = 60.0; // 로딩·셰이더 컴파일 대기 상한(실제 시간, 넘으면 진행)

	// Lyra 탄착 디버그 점: FColor::Red, 크기 = lyra.Weapon.DrawBulletHitRadius(기본 3), 수명도 반경 값(원본 실수, :413).
	const TCHAR* const HitDurationCVar = TEXT("lyra.Weapon.DrawBulletHitDuration");
	const TCHAR* const HitRadiusCVar = TEXT("lyra.Weapon.DrawBulletHitRadius");
	constexpr float ImpactMarkerSize = 14.0f;
	constexpr double ImpactMarkerLift = 5.0;   // 탄착 표시를 벽에서 카메라 쪽으로 띄우는 거리(cm)
	const FColor VolleyColors[] = { FColor(255, 110, 0), FColor(0, 230, 255) }; // 1차 주황, 2차 청록
	const TCHAR* const VolleyColorNames[] = { TEXT("orange"), TEXT("cyan") };
	const FColor PredictedColors[] = { FColor(255, 200, 140), FColor(160, 245, 255) }; // 반동 예측 조준선(연사 색을 옅게)
	constexpr float PredictedPointSize = 7.0f;
	constexpr float PredictedLineThickness = 1.5f;
	constexpr int32 HudLines = 8;
	constexpr float HudTextScale = 1.6f; // 엔진 작은 폰트 배율(이전 화면 메시지 배율과 같음)

	// 처치 확인 표적.
	constexpr double TargetChestOffsetZ = 20.0;     // 캡슐 중심에서 가슴까지(cm). 머리(약점)는 약 +65
	constexpr double TargetWaitMaxSecs = 25.0;      // 표적 준비(배치·체력 가득) 대기 상한(게임 시간)
	constexpr double TargetRespawnFallbackSecs = 8.0; // 폰 없는 상태가 이만큼 이어지면 직접 표적 위치에 재시작
	constexpr int32 TargetSettleFrames = 60;        // 배치 후 바닥에 안착할 때까지 기다리는 프레임
	constexpr double TargetDriftCm = 30.0;          // 이보다 밀려나면 다시 배치
	constexpr int32 KillShotCap = 30;               // 처치 확인 연사당 사격 상한

	enum class EStep : uint8 { WaitWorld, WaitWeapon, Settle, Aim, Fire, Observe, Hold, Done };

	/** 마지막 실행 결과. 실행 중에는 Running. */
	FTunerPIERunResult GLastRun;

	/**
	 * 표시 스탯 검사: 프로퍼티 경로 스탯(WeaponId가 있으면 같은 무기)이거나, 같은 무기 전투 프로필의 반동 스탯(v0.7 S4).
	 * WeaponId가 None이면 반동 스탯은 프로필을 확인할 수 없어 거부.
	 */
	TValueOrError<void, FString> ValidateDisplayStat(FName StatId, FName WeaponId)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
		if (!Desc)
		{
			return MakeError(FString::Printf(TEXT("표시 스탯 %s 없음"), *StatId.ToString()));
		}
		if (Desc->AccessorType == TEXT("PropertyPath"))
		{
			if (!WeaponId.IsNone() && Spread::FindWeaponForObjectPath(Desc->ObjectPath) != WeaponId)
			{
				return MakeError(FString::Printf(TEXT("표시 스탯 %s는 %s 무기의 스탯이 아님"), *StatId.ToString(), *WeaponId.ToString()));
			}
			return MakeValue();
		}
		if (Desc->AccessorType == Recoil::GetAccessorType() && !WeaponId.IsNone())
		{
			const TValueOrError<FString, FString> Profile = Recoil::FindProfileForWeapon(WeaponId);
			if (Profile.HasValue() && Profile.GetValue() == Desc->ObjectPath)
			{
				return MakeValue();
			}
			return MakeError(FString::Printf(TEXT("표시 스탯 %s는 %s 무기 전투 프로필의 스탯이 아님(%s)"), *StatId.ToString(), *WeaponId.ToString(),
				Profile.HasValue() ? *Profile.GetValue() : *Profile.GetError()));
		}
		return MakeError(FString::Printf(TEXT("표시 스탯 %s는 프로퍼티 경로·반동 스탯이 아님"), *StatId.ToString()));
	}

	const TCHAR* StepName(EStep Step)
	{
		switch (Step)
		{
		case EStep::WaitWorld: return TEXT("WaitWorld");
		case EStep::WaitWeapon: return TEXT("WaitWeapon");
		case EStep::Settle: return TEXT("Settle");
		case EStep::Aim: return TEXT("Aim");
		case EStep::Fire: return TEXT("Fire");
		case EStep::Observe: return TEXT("Observe");
		case EStep::Hold: return TEXT("Hold");
		default: return TEXT("Done");
		}
	}

	/**
	 * 폰이 가진 원거리 무기 인스턴스. 장비 인스턴스의 outer는 폰이다(LyraEquipmentManagerComponent.cpp:86).
	 * NameFilter가 있으면 클래스 이름에 그 문자열이 든 것만(교체 직후 GC 전의 이전 무기를 거르기 위해).
	 */
	UObject* FindRangedWeapon(APawn* Pawn, const FString& NameFilter)
	{
		UClass* RangedClass = FindObject<UClass>(nullptr, RangedWeaponClassPath);
		if (!RangedClass || !Pawn)
		{
			return nullptr;
		}
		TArray<UObject*> Objects;
		GetObjectsWithOuter(Pawn, Objects, EGetObjectsFlags::None);
		for (UObject* Obj : Objects)
		{
			// BP 재컴파일 뒤 남은 이전 인스턴스(REINST_ 클래스, NewerVersionExists)는 건너뛴다.
			if (IsValid(Obj) && Obj->IsA(RangedClass) && !Obj->HasAnyFlags(RF_NewerVersionExists)
				&& !Obj->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists)
				&& (NameFilter.IsEmpty() || Obj->GetClass()->GetName().Contains(NameFilter)))
			{
				return Obj;
			}
		}
		return nullptr;
	}

	UActorComponent* FindComponentByClassPath(const AActor* Actor, const TCHAR* ClassPath)
	{
		UClass* Class = FindObject<UClass>(nullptr, ClassPath);
		return (Actor && Class) ? Actor->FindComponentByClass(Class) : nullptr;
	}

	/** 리플렉션으로 UFUNCTION을 부른다. SetParams로 인자를 채우고, 호출 뒤 ReadParams로 반환값을 읽는다. */
	bool CallFunction(UObject* Target, FName FuncName, TFunctionRef<void(UFunction*, uint8*)> SetParams, TFunctionRef<void(UFunction*, uint8*)> ReadParams)
	{
		UFunction* Func = Target ? Target->FindFunction(FuncName) : nullptr;
		if (!Func)
		{
			return false;
		}
		FStructOnScope Params(Func);
		SetParams(Func, Params.GetStructMemory());
		Target->ProcessEvent(Func, Params.GetStructMemory());
		ReadParams(Func, Params.GetStructMemory());
		return true;
	}

	/**
	 * 서버 PIE 월드에서 첫 플레이어에게 아이템을 지급하고 퀵바 빈 슬롯에 넣어 활성화한다.
	 * Lyra 무기 스포너와 같은 경로: 인벤토리 AddItemDefinition → 퀵바 AddItemToSlot → SetActiveSlotIndex.
	 */
	/** PIE 서버 월드(Play As Client의 데디케이티드 서버). */
	UWorld* FindServerWorld()
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType == EWorldType::PIE && World && World->GetNetMode() == NM_DedicatedServer)
			{
				return World;
			}
		}
		return nullptr;
	}

	/**
	 * 무기 인스턴스(PIE 사본)의 숫자 프로퍼티를 바꾸고 다시 읽은 값을 돌려준다. 에셋(CDO)은 건드리지 않는다.
	 * float·double·정수 모두 처리(C++ float UPROPERTY, BP double 변수).
	 */
	TValueOrError<double, FString> SetInstanceNumber(UObject* Obj, const FString& Name, double Value)
	{
		FNumericProperty* Prop = Obj ? CastField<FNumericProperty>(Obj->GetClass()->FindPropertyByName(FName(*Name))) : nullptr;
		if (!Prop)
		{
			return MakeError(FString::Printf(TEXT("%s에 숫자 프로퍼티 %s 없음"), *GetNameSafe(Obj), *Name));
		}
		void* Ptr = Prop->ContainerPtrToValuePtr<void>(Obj);
		if (Prop->IsFloatingPoint())
		{
			Prop->SetFloatingPointPropertyValue(Ptr, Value);
			return MakeValue(Prop->GetFloatingPointPropertyValue(Ptr));
		}
		Prop->SetIntPropertyValue(Ptr, FMath::RoundToInt64(Value));
		return MakeValue(static_cast<double>(Prop->GetSignedIntPropertyValue(Ptr)));
	}

	/** 서버에서 퀵바 활성 슬롯을 바꾼다(점사 중 교체 검증, v0.7 S5). */
	TValueOrError<void, FString> SetActiveSlotOnServer(int32 Slot)
	{
		UWorld* ServerWorld = FindServerWorld();
		APlayerController* ServerPC = ServerWorld ? ServerWorld->GetFirstPlayerController() : nullptr;
		UActorComponent* QuickBar = FindComponentByClassPath(ServerPC, TEXT("/Script/LyraGame.LyraQuickBarComponent"));
		if (!QuickBar)
		{
			return MakeError(TEXT("서버 퀵바를 찾지 못함"));
		}
		CallFunction(QuickBar, TEXT("SetActiveSlotIndex"),
			[Slot](UFunction* F, uint8* P)
			{
				CastFieldChecked<FIntProperty>(F->FindPropertyByName(TEXT("NewIndex")))->SetPropertyValue_InContainer(P, Slot);
			},
			[](UFunction*, uint8*) {});
		return MakeValue();
	}

	TValueOrError<void, FString> GiveItemOnServer(UClass* ItemDef)
	{
		UWorld* ServerWorld = FindServerWorld();
		APlayerController* ServerPC = ServerWorld ? ServerWorld->GetFirstPlayerController() : nullptr;
		UActorComponent* Inventory = FindComponentByClassPath(ServerPC, TEXT("/Script/LyraGame.LyraInventoryManagerComponent"));
		UActorComponent* QuickBar = FindComponentByClassPath(ServerPC, TEXT("/Script/LyraGame.LyraQuickBarComponent"));
		if (!Inventory || !QuickBar)
		{
			return MakeError(TEXT("서버 월드·PC·인벤토리·퀵바를 찾지 못함"));
		}

		UObject* Item = nullptr;
		CallFunction(Inventory, TEXT("AddItemDefinition"),
			[ItemDef](UFunction* F, uint8* P)
			{
				CastFieldChecked<FClassProperty>(F->FindPropertyByName(TEXT("ItemDef")))->SetObjectPropertyValue_InContainer(P, ItemDef);
				CastFieldChecked<FIntProperty>(F->FindPropertyByName(TEXT("StackCount")))->SetPropertyValue_InContainer(P, 1);
			},
			[&Item](UFunction* F, uint8* P)
			{
				Item = CastFieldChecked<FObjectPropertyBase>(F->FindPropertyByName(TEXT("ReturnValue")))->GetObjectPropertyValue_InContainer(P);
			});
		if (!Item)
		{
			return MakeError(TEXT("AddItemDefinition 실패"));
		}

		int32 Slot = INDEX_NONE;
		CallFunction(QuickBar, TEXT("GetNextFreeItemSlot"), [](UFunction*, uint8*) {},
			[&Slot](UFunction* F, uint8* P)
			{
				Slot = CastFieldChecked<FIntProperty>(F->FindPropertyByName(TEXT("ReturnValue")))->GetPropertyValue_InContainer(P);
			});
		if (Slot == INDEX_NONE)
		{
			return MakeError(TEXT("퀵바 빈 슬롯 없음"));
		}
		CallFunction(QuickBar, TEXT("AddItemToSlot"),
			[Slot, Item](UFunction* F, uint8* P)
			{
				CastFieldChecked<FIntProperty>(F->FindPropertyByName(TEXT("SlotIndex")))->SetPropertyValue_InContainer(P, Slot);
				CastFieldChecked<FObjectPropertyBase>(F->FindPropertyByName(TEXT("Item")))->SetObjectPropertyValue_InContainer(P, Item);
			},
			[](UFunction*, uint8*) {});
		// Server RPC지만 서버에서 부르면 바로 실행된다.
		CallFunction(QuickBar, TEXT("SetActiveSlotIndex"),
			[Slot](UFunction* F, uint8* P)
			{
				CastFieldChecked<FIntProperty>(F->FindPropertyByName(TEXT("NewIndex")))->SetPropertyValue_InContainer(P, Slot);
			},
			[](UFunction*, uint8*) {});
		return MakeValue();
	}

	class FRunner
	{
	public:
		FString CsvPath;
		FTunerPIERunSpec Spec;
		double WallStart = 0.0;

		// 실행 전 고정 타임스텝 설정(끝나면 복원).
		// 실행 전 고정 프레임레이트 설정(UEngine, 끝나면 복원). PrevFixedDeltaTime에는 이전 FixedFrameRate를 둔다.
		bool bPrevUseFixedTimeStep = false;
		double PrevFixedDeltaTime = 0.0;
		bool bFixedStepApplied = false;

		// 실행 전 에디터 백그라운드 절전 설정(끝나면 복원).
		bool bPrevThrottleCPU = false;
		bool bThrottleApplied = false;

		// 단계별 실제 시간·프레임(첫 PIE 로딩 끊김, 포커스 영향 확인용).
		double StepWallStart = 0.0;
		uint64 StepFrameStart = 0;
		double RunWallStart = 0.0;
		uint64 RunFrameStart = 0;
		bool bLoadingWaitLogged = false;

		// 실행 전 봇 수 덮어쓰기 설정(끝나면 복원).
		TWeakObjectPtr<UObject> DevSettings;
		FBoolProperty* OverrideBotProp = nullptr;
		FIntProperty* NumBotsProp = nullptr;
		bool bPrevOverrideBots = false;
		int32 PrevNumBots = 0;
		bool bNoBotsApplied = false;

		EStep Step = EStep::WaitWorld;
		double StepStartTime = 0.0;
		int32 StableFrames = 0;
		double PrevMult = -1.0;
		FString Result;
		FTunerPIELogger Logger;

		TWeakObjectPtr<UWorld> ClientWorld;
		TWeakObjectPtr<APlayerController> PC;
		TWeakObjectPtr<APawn> Pawn;
		TWeakObjectPtr<UObject> Weapon;
		TWeakObjectPtr<UAbilitySystemComponent> ASC;

		TStrongObjectPtr<UClass> ItemDef;
		FString WeaponFilter;
		bool bItemGiven = false;

		TStrongObjectPtr<ULevelEditorPlaySettings> PlaySettings;
		TStrongObjectPtr<UInputAction> AdsAction;
		TStrongObjectPtr<UInputAction> FireAutoAction;
		TStrongObjectPtr<UInputAction> FireAction;

		FDelegateHandle PostTickHandle;
		FTSTicker::FDelegateHandle TickerHandle;

		// 점사 중 교체(v0.7 S5): 바꾼 뒤 발 수는 클라 전투 subsystem 커밋 기록으로 센다.
		bool bSwapped = false;
		int32 SwapEventIndex = 0;

		// 연사·대기.
		int32 Volley = 0;
		bool bContinueRequested = false;
		double HoldWallStart = 0.0;

		// 측정 격리: 실행 전 lyratuner.Combat.Enable 값(끝나면 복원).
		bool bCombatCVarApplied = false;
		int32 PrevCombatEnable = 1;

		// 탄착 기록: 실행 전 Lyra 콘솔 변수 값(끝나면 복원), 사격 시작 카메라, 이미 기록한 점.
		bool bHitCVarsApplied = false;
		float PrevHitDuration = 0.0f;
		float LyraHitRadius = 3.0f;
		bool bHaveCamera = false;
		FVector CamLoc = FVector::ZeroVector;
		FVector CamFwd = FVector::ForwardVector;
		TArray<FVector> SeenImpacts;

		// 반동 비교: PIE 무기 인스턴스 클래스 경로(프로필 찾기).
		FString WeaponClassPath;

		// 녹화 실행(창 크기 지정): 엔진 화면 메시지(붉은 경고 등)를 실행 중에만 끈다(끝나면 복원).
		bool bPrevScreenMessages = true;
		bool bQuietScreenApplied = false;

		/** DisableAllScreenMessages와 같은 전역(UnrealEngine.cpp:10596). 우리 HUD는 디버그 그리기 서비스라 영향 없음. */
		void ApplyQuietScreen()
		{
			bPrevScreenMessages = GAreScreenMessagesEnabled;
			GAreScreenMessagesEnabled = false;
			bQuietScreenApplied = true;
		}

		void RestoreQuietScreen()
		{
			if (bQuietScreenApplied)
			{
				GAreScreenMessagesEnabled = bPrevScreenMessages;
				bQuietScreenApplied = false;
			}
		}

		// 화면 표시: 표시 스탯과 처음 읽은 값.
		const FTunerStatDesc* DisplayDesc = nullptr;
		TOptional<double> InitialDisplayValue;

		// 처치 확인 표적(서버 월드 객체). 체력 콜백은 표적 ASC(PlayerState 소유, 리스폰해도 같음)에 건다.
		TWeakObjectPtr<AController> TargetController;
		TWeakObjectPtr<APawn> TargetPawn;
		TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
		FDelegateHandle TargetHealthHandle;
		FGameplayAttribute HealthAttr;
		FGameplayAttribute MaxHealthAttr;
		FTransform TargetTransform;
		bool bHaveTargetTransform = false;
		uint64 TargetPlacedFrame = 0;
		double TargetMissingSince = -1.0;
		bool bRestartRequested = false;
		bool bTargetKilledThisVolley = false;
		double TargetHealth = 0.0;
		double TargetMaxHealth = 0.0;
		double TargetCamDistanceM = 0.0;
		FName DamageStatId;

		void AddInfo(const FString& Note)
		{
			Logger.AddNote(FString::Printf(TEXT("[%s] %s"), StepName(Step), *Note));
			UE_LOG(LogLyraTunerPIEDriver, Log, TEXT("[PIERun] %s"), *Note);
		}

		UEnhancedInputLocalPlayerSubsystem* GetInputSubsystem() const
		{
			const APlayerController* Controller = PC.Get();
			return Controller ? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Controller->GetLocalPlayer()) : nullptr;
		}

		void SetInput(UInputAction* Action, bool bPressed, bool bLog = true)
		{
			UEnhancedInputLocalPlayerSubsystem* Sub = GetInputSubsystem();
			if (!Sub || !Action)
			{
				return;
			}
			if (bPressed)
			{
				const FInputActionValue Value(Action->ValueType, FVector(1.0, 0.0, 0.0));
				Sub->StartContinuousInputInjectionForAction(Action, Value, TArray<UInputModifier*>(), TArray<UInputTrigger*>());
			}
			else
			{
				Sub->StopContinuousInputInjectionForAction(Action);
			}
			if (bLog)
			{
				AddInfo(FString::Printf(TEXT("input %s %s"), *Action->GetName(), bPressed ? TEXT("down") : TEXT("up")));
			}
		}

		/** 연타(bTapFire)에서 지금 사격 입력이 눌려 있는지. */
		bool bTapPressed = false;

		void EnterStep(EStep NewStep, double Now)
		{
			LogStepWall();
			Step = NewStep;
			StepStartTime = Now;
			StepWallStart = FPlatformTime::Seconds();
			StepFrameStart = GFrameCounter;
			AddInfo(FString::Printf(TEXT("step %s at %.4f"), StepName(NewStep), Now));
		}

		/** 끝나는 단계의 실제 시간·프레임 수·실효 fps(게임 시간 대비 실제 시간 배속)를 메모로 남긴다. */
		void LogStepWall()
		{
			const uint64 Frames = GFrameCounter - StepFrameStart;
			const double Wall = FPlatformTime::Seconds() - StepWallStart;
			if (StepWallStart > 0.0 && Frames > 0 && Wall > 0.0)
			{
				const double Fps = static_cast<double>(Frames) / Wall;
				AddInfo(FString::Printf(TEXT("wall %s %.2fs %llu frames %.1f fps (game speed x%.2f)"), StepName(Step), Wall, Frames, Fps,
					Spec.FixedFps > 0.0 ? Fps / Spec.FixedFps : 1.0));
			}
		}

		/** 클라 PIE 월드의 모든 액터 틱이 끝난 뒤 호출된다. 같은 프레임의 사격(PC 틱)과 무기 틱 이후 값이다. */
		void OnWorldPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
		{
			if (Step == EStep::Done || !World)
			{
				return;
			}
			// 처치 확인: 서버 월드에서 표적 봇을 배치·정지하고 체력을 읽는다(플레이어 접속 전부터).
			if (Spec.bKillCheck && World->WorldType == EWorldType::PIE && World->GetNetMode() == NM_DedicatedServer)
			{
				TickServerTarget(World);
				return;
			}
			if (!ClientWorld.IsValid())
			{
				if (World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Client)
				{
					return;
				}
				ClientWorld = World;
				AddInfo(FString::Printf(TEXT("client world %s"), *World->GetMapName()));
				EnterStep(EStep::WaitWeapon, World->GetTimeSeconds());
			}
			if (World != ClientWorld.Get())
			{
				return;
			}

			const double Now = World->GetTimeSeconds();
			const double Elapsed = Now - StepStartTime;

			if (Step == EStep::WaitWeapon)
			{
				APlayerController* Controller = World->GetFirstPlayerController();
				APawn* ControlledPawn = Controller ? Controller->GetPawn() : nullptr;
				UAbilitySystemComponent* FoundASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(ControlledPawn);
				// 이미 같은 무기를 들고 있으면(권총은 시작 무기) 지급하지 않는다. 같은 종류를 또 주면 해제된 이전
				// 인스턴스가 GC 전까지 남아 Tick하지 않는 쪽을 읽게 된다(12-04 권총 실행에서 확인).
				if (ItemDef && !bItemGiven && FoundASC && FindRangedWeapon(ControlledPawn, WeaponFilter))
				{
					bItemGiven = true;
					AddInfo(FString::Printf(TEXT("already holding %s, not giving"), *WeaponFilter));
				}
				if (ItemDef && !bItemGiven && FoundASC && FindRangedWeapon(ControlledPawn, FString()))
				{
					// 기본 무기 장착까지 끝난 뒤 지급한다(먼저 주면 기본 무기 장착이 덮어쓸 수 있음).
					bItemGiven = true;
					const TValueOrError<void, FString> Given = GiveItemOnServer(ItemDef.Get());
					AddInfo(Given.HasError() ? FString::Printf(TEXT("give FAIL %s"), *Given.GetError()) : FString::Printf(TEXT("give %s"), *ItemDef->GetName()));
					if (Given.HasError())
					{
						Finish(TEXT("FAIL give item"));
					}
					return;
				}
				UObject* FoundWeapon = FindRangedWeapon(ControlledPawn, WeaponFilter);
				if (FoundWeapon && FoundASC && (!ItemDef || bItemGiven))
				{
					PC = Controller;
					Pawn = ControlledPawn;
					Weapon = FoundWeapon;
					ASC = FoundASC;
					Logger.Start(World, FoundWeapon, FoundASC);
					AddInfo(FString::Printf(TEXT("pawn %s weapon %s asc %s"),
						*ControlledPawn->GetName(), *FoundWeapon->GetClass()->GetName(), *FoundASC->GetName()));
					WeaponClassPath = FoundWeapon->GetClass()->GetPathName();
					BindServerRecord();
					if (!ApplyInstanceOverrides(FoundWeapon))
					{
						Finish(TEXT("FAIL instance override"));
						return;
					}
					if (DisplayDesc)
					{
						const TValueOrError<double, FString> Initial = ReadDisplayValue();
						if (Initial.HasValue())
						{
							InitialDisplayValue = Initial.GetValue();
						}
						AddInfo(Initial.HasValue() ? FString::Printf(TEXT("display %s = %.6f"), *DisplayDesc->StatId.ToString(), Initial.GetValue())
							: FString::Printf(TEXT("display %s read FAIL %s"), *DisplayDesc->StatId.ToString(), *Initial.GetError()));
					}
					EnterStep(EStep::Settle, Now);
				}
				return;
			}

			// PIE 중 승인·저장하면 무기 BP가 재컴파일되어 PIE 무기 인스턴스가 새 객체로 바뀐다(12-05 확인). 새 것을 다시 찾는다.
			if (Pawn.IsValid() && (!Weapon.IsValid() || Weapon->HasAnyFlags(RF_NewerVersionExists)
				|| Weapon->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists)))
			{
				if (UObject* NewWeapon = FindRangedWeapon(Pawn.Get(), WeaponFilter))
				{
					Weapon = NewWeapon;
					Logger.RebindWeapon(NewWeapon);
					AddInfo(FString::Printf(TEXT("weapon reinstanced -> %s"), *NewWeapon->GetName()));
				}
			}
			if (!Pawn.IsValid() || !Weapon.IsValid() || PC.IsValid() == false || PC->GetPawn() != Pawn.Get())
			{
				Finish(FString::Printf(TEXT("FAIL %s lost"), !Pawn.IsValid() ? TEXT("pawn") : (!Weapon.IsValid() ? TEXT("weapon") : TEXT("controller"))));
				return;
			}

			const TOptional<FTunerPIEFrame> State = ReadWeaponState(Weapon.Get());
			if (!State)
			{
				Finish(TEXT("FAIL cannot read weapon debug values"));
				return;
			}
			const FTunerPIEFrame& Sample = *State;

			if (Spec.bMarkImpacts && (Step == EStep::Fire || Step == EStep::Observe))
			{
				ScanImpacts(World);
			}
			UpdateHud();

			switch (Step)
			{
			case EStep::Settle:
			{
				// 장착 직후 heat는 범위 중간이다. 최소(0)까지 식은 뒤 조준을 시작한다.
				const bool bHeatReady = (Elapsed >= SettleSecs && Sample.Heat <= 1e-6) || Elapsed >= SettleMaxSecs;
				// 첫 PIE는 로딩·셰이더 컴파일이 실제 시간으로 이어진다. 끝날 때까지 기다린다(상한은 실제 시간, 넘으면 메모만 남기고 진행).
				int32 ShaderJobs = 0;
				int32 CompilingAssets = 0;
				if (bHeatReady && !IsLoadingIdle(ShaderJobs, CompilingAssets)
					&& FPlatformTime::Seconds() - StepWallStart < LoadingWaitMaxWallSecs)
				{
					if (!bLoadingWaitLogged)
					{
						bLoadingWaitLogged = true;
						AddInfo(FString::Printf(TEXT("waiting loading: async %d shaders %d assets %d"), IsAsyncLoading() ? 1 : 0, ShaderJobs, CompilingAssets));
					}
					break;
				}
				if (bHeatReady && bLoadingWaitLogged)
				{
					bLoadingWaitLogged = false;
					AddInfo(FString::Printf(TEXT("loading %s: async %d shaders %d assets %d"), IsLoadingIdle(ShaderJobs, CompilingAssets) ? TEXT("idle") : TEXT("wait timeout"),
						IsAsyncLoading() ? 1 : 0, ShaderJobs, CompilingAssets));
				}
				// 처치 확인은 표적이 배치·안착하고 체력이 가득일 때까지 기다린다(처치 뒤 리스폰 포함).
				if (bHeatReady && Spec.bKillCheck && !IsTargetReady())
				{
					if (Elapsed >= TargetWaitMaxSecs)
					{
						Finish(FString::Printf(TEXT("FAIL target not ready (pawn %s, health %.2f / %.2f, immune %d)"),
							TargetPawn.IsValid() ? TEXT("ok") : TEXT("none"), TargetHealth, TargetMaxHealth, IsTargetDamageImmune() ? 1 : 0));
					}
					break;
				}
				if (bHeatReady)
				{
					AddInfo(FString::Printf(TEXT("settle heat %.6f"), Sample.Heat));
					if (Spec.bAim)
					{
						SetInput(AdsAction.Get(), true);
					}
					EnterStep(EStep::Aim, Now);
				}
				break;
			}
			case EStep::Aim:
				if (Spec.bKillCheck)
				{
					AimAtTarget();
				}
				// 조준이 아니어도 정지 배율이 FInterpTo로 보간되므로 배율이 멈출 때까지 기다린다.
				StableFrames = FMath::Abs(Sample.Multiplier - PrevMult) < 1e-6 ? StableFrames + 1 : 0;
				if (StableFrames >= AimStableFrames || Elapsed >= AimMaxSecs)
				{
					AddInfo(FString::Printf(TEXT("pose mult %.6f stable %d"), Sample.Multiplier, StableFrames));
					// 사격 입력 전에 활성화된 사격 어빌리티(사람이 PIE 창을 클릭한 경우 등)는 세지 않는다.
					Volley = Logger.MarkVolleyStart();
					AddInfo(FString::Printf(TEXT("volley %d / %d"), Volley, Spec.VolleyCount));
					if (UTunerCombatSubsystem* Combat = GetCombatSubsystem())
					{
						Combat->ClearBurstEvents();
						Combat->SetBurstRecording(true);
					}
					bSwapped = false;
					LogCameraAim(World);
					DrawPredictedAim(World);
					bTargetKilledThisVolley = false;
					SetInput(FireAutoAction.Get(), true);
					SetInput(FireAction.Get(), true);
					bTapPressed = true;
					EnterStep(EStep::Fire, Now);
				}
				break;
			case EStep::Fire:
			{
				// 사격 N발이 기록된 프레임 끝에서 뗀다. 다음 재활성화는 최소 FireDelay 뒤라 N발에서 멈춘다.
				if (Spec.SwapAfterShot > 0 && !bSwapped && CountVolleyShots() >= Spec.SwapAfterShot)
				{
					SwapToStartWeapon();
				}
				const int32 FireShots = CountFireShots();
				// 처치 확인은 표적이 쓰러지면 바로 멈춘다(시신 명중을 피함).
				if (FireShots >= Spec.ShotCount || Elapsed >= FireMaxSecs || (Spec.bKillCheck && bTargetKilledThisVolley))
				{
					SetInput(FireAutoAction.Get(), false);
					SetInput(FireAction.Get(), false);
					AddInfo(FString::Printf(TEXT("fire shots %d / %d"), FireShots, Spec.ShotCount));
					EnterStep(EStep::Observe, Now);
				}
				else if (Spec.bTapFire)
				{
					// 단발 무기: 1프레임 누름·1프레임 뗌을 반복한다(사람이 최대한 빨리 연타하는 것과 같음).
					bTapPressed = !bTapPressed;
					SetInput(FireAutoAction.Get(), bTapPressed, /*bLog*/ false);
					SetInput(FireAction.Get(), bTapPressed, /*bLog*/ false);
				}
				break;
			}
			case EStep::Observe:
				if (Elapsed >= Spec.ObserveSecs)
				{
					const int32 FireShots = CountFireShots();
					if (Spec.bKillCheck)
					{
						// 처치로 일찍 멈추므로 발 수 검사 대신 처치 비교를 한다(연사 끝 시점 에셋 값으로 예측).
						EvaluateKill(Volley, FireShots);
					}
					else if (FireShots < Spec.ShotCount)
					{
						SetInput(AdsAction.Get(), false);
						Finish(FString::Printf(TEXT("FAIL volley %d only %d of %d shots"), Volley, FireShots, Spec.ShotCount));
						break;
					}
					if (Spec.VolleyCount > 1 && !Spec.bKillCheck)
					{
						// 그 시점의 에셋 값으로 예측한다(대기 중 승인하면 다음 연사는 새 값).
						CompareVolley(Volley);
					}
					if (Volley < Spec.VolleyCount)
					{
						if (Spec.bHoldBetweenVolleys)
						{
							bContinueRequested = false;
							HoldWallStart = FPlatformTime::Seconds();
							GLastRun.bWaitingForContinue = true;
							AddInfo(TEXT("hold: waiting for ContinueSpreadRun"));
							EnterStep(EStep::Hold, Now);
						}
						else
						{
							EnterStep(EStep::Settle, Now);
						}
					}
					else
					{
						SetInput(AdsAction.Get(), false);
						Finish(TEXT("OK"));
					}
				}
				break;
			case EStep::Hold:
				if (bContinueRequested)
				{
					bContinueRequested = false;
					GLastRun.bWaitingForContinue = false;
					WallStart = FPlatformTime::Seconds();
					AddInfo(TEXT("continue"));
					EnterStep(EStep::Settle, Now);
				}
				break;
			default:
				break;
			}
			PrevMult = Sample.Multiplier;
		}

		void Finish(const FString& InResult)
		{
			if (Step == EStep::Done)
			{
				return;
			}
			Result = InResult;
			// 점사 기록은 PIE가 끝나기 전에 복사해 둔다
			TArray<FTunerBurstEvent> BurstEvents;
			if (UTunerCombatSubsystem* Combat = GetCombatSubsystem())
			{
				BurstEvents = Combat->GetBurstEvents();
				Combat->SetBurstRecording(false);
				Combat->ClearBurstEvents();
			}
			if (UEnhancedInputLocalPlayerSubsystem* Sub = GetInputSubsystem())
			{
				for (UInputAction* Action : { AdsAction.Get(), FireAutoAction.Get(), FireAction.Get() })
				{
					if (Action)
					{
						Sub->StopContinuousInputInjectionForAction(Action);
					}
				}
			}
			FWorldDelegates::OnWorldPostActorTick.Remove(PostTickHandle);
			UnbindTargetHealth();
			LogStepWall();
			if (RunWallStart > 0.0)
			{
				const double Wall = FPlatformTime::Seconds() - RunWallStart;
				AddInfo(FString::Printf(TEXT("wall total %.2fs %llu frames %.1f fps"), Wall, GFrameCounter - RunFrameStart,
					Wall > 0.0 ? static_cast<double>(GFrameCounter - RunFrameStart) / Wall : 0.0));
			}
			RestoreFixedStep();
			RestoreBackgroundThrottle();
			RestoreBots();
			RestoreHitCVars();
			RestoreCombatCVar();
			RestoreQuietScreen();
			ClearHud();
			Logger.Stop(Result);
			Step = EStep::Done;
			const TValueOrError<void, FString> Written = WriteCsv(Logger.GetLog(), CsvPath);

			const FTunerPIESpreadLog& Full = Logger.GetLog();
			const bool bMultiVolley = Full.VolleyStartFrames.Num() > 1;
			// 연사가 여러 번이면 요약은 마지막 연사 기준(연사 사이 대기가 간격에 섞이지 않게).
			const FTunerPIESpreadLog Last = bMultiVolley ? SliceVolley(Full, Full.VolleyStartFrames.Num() - 1) : Full;
			GLastRun.State = Result.StartsWith(TEXT("OK")) ? ETunerPIERunState::Succeeded : ETunerPIERunState::Failed;
			GLastRun.bWaitingForContinue = false;
			GLastRun.Log = Full;
			GLastRun.Summary = Summarize(Last);
			GLastRun.Message = FormatSummary(Last, GLastRun.Summary);
			GLastRun.VolleyImpacts = SummarizeImpacts(Full);
			if (Written.HasError())
			{
				GLastRun.Message += TEXT(" / ") + Written.GetError();
			}

			// 시뮬레이터 예측과 비교해 CSV 옆 .md로 남긴다. 연사가 여러 번이면 연사가 끝날 때마다 비교해 둔 것을 모은다.
			FString Md;
			if (bMultiVolley)
			{
				if (GLastRun.VolleyCompares.Num() > 0)
				{
					GLastRun.bCompared = true;
					GLastRun.Compare = GLastRun.VolleyCompares.Last();
				}
				for (int32 i = 0; i < GLastRun.VolleyCompares.Num(); ++i)
				{
					Md += FString::Printf(TEXT("## %d차 연사\n\n%s\n"), i + 1, *GLastRun.VolleyCompares[i].Markdown);
				}
			}
			else if (Spec.bKillCheck)
			{
				// 처치 확인은 표적을 조준하느라 시선이 바뀌고 일찍 멈추므로 탄퍼짐 비교를 하지 않는다.
			}
			else if (CompareBurstRun(BurstEvents))
			{
				// 점사 무기: 발사 간격이 점사로 끊겨 탄퍼짐 시뮬(고정 간격)과 비교하지 않는다. 반동은 실측 시각 재생이라 비교(교체 실행 제외).
				Md = GLastRun.BurstCompare.Markdown;
				GLastRun.Message += FString::Printf(TEXT(" / 점사 %s"), GLastRun.BurstCompare.bPass ? TEXT("PASS") : TEXT("MISMATCH"));
				if (Result.StartsWith(TEXT("OK")) && !bSwapped)
				{
					CompareRecoilVolley(1, Full);
				}
			}
			else
			{
				TValueOrError<FTunerPIECompareReport, FString> Compared = CompareWithSim(Full, Spec.bAim, Spec.bTapFire, Spec.InstanceOverrides);
				if (Compared.HasValue())
				{
					GLastRun.bCompared = true;
					GLastRun.Compare = Compared.StealValue();
					Md = GLastRun.Compare.Markdown;
				}
				else
				{
					GLastRun.Message += TEXT(" / compare: ") + Compared.GetError();
				}
				if (Result.StartsWith(TEXT("OK")))
				{
					CompareRecoilVolley(1, Full);
				}
			}
			if (GLastRun.RecoilCompares.Num() > 0)
			{
				Md += TEXT("\n");
				TArray<FString> Verdicts;
				for (const FTunerPIERecoilReport& R : GLastRun.RecoilCompares)
				{
					Md += R.Markdown + TEXT("\n");
					Verdicts.Add(FString::Printf(TEXT("%d차 %s(최대 %.4f°)"), R.Volley, R.bPass ? TEXT("PASS") : TEXT("MISMATCH"), R.MaxShotErrorDeg));
				}
				GLastRun.Message += FString::Printf(TEXT(" / 반동 %s"), *FString::Join(Verdicts, TEXT(", ")));
				const FString RecoilBase = FPaths::Combine(FPaths::GetPath(CsvPath), FPaths::GetBaseFilename(CsvPath));
				const TValueOrError<void, FString> RecoilWritten = WriteRecoilCsvs(GLastRun.RecoilCompares, RecoilBase);
				if (RecoilWritten.HasError())
				{
					GLastRun.Message += TEXT(" / ") + RecoilWritten.GetError();
				}
			}
			if (GLastRun.VolleyImpacts.Num() > 0)
			{
				Md += TEXT("\n### 실측 탄착(조준 방향에서 벗어난 각도)\n\n| 연사 | 색 | 탄착 | 평균 | 최대 |\n|---:|---|---:|---:|---:|\n");
				for (const FTunerPIEVolleyImpacts& V : GLastRun.VolleyImpacts)
				{
					Md += FString::Printf(TEXT("| %d | %s | %d | %.3f° | %.3f° |\n"), V.Volley,
						VolleyColorNames[FMath::Clamp(V.Volley - 1, 0, 1)], V.ImpactCount, V.MeanOffsetDeg, V.MaxOffsetDeg);
				}
			}
			if (Spec.bKillCheck)
			{
				Md += FormatKillMarkdown(GLastRun.KillVolleys);
				const bool bAllPass = GLastRun.KillVolleys.Num() == Spec.VolleyCount
					&& !GLastRun.KillVolleys.ContainsByPredicate([](const FTunerPIEKillVolley& V) { return !V.bPass; });
				TArray<FString> Verdicts;
				for (const FTunerPIEKillVolley& V : GLastRun.KillVolleys)
				{
					Verdicts.Add(FString::Printf(TEXT("%d차 %s"), V.Volley, *V.Verdict));
				}
				GLastRun.Message = FString::Printf(TEXT("처치 확인 %s: %s / 결과 %s"), bAllPass ? TEXT("PASS") : TEXT("FAIL"),
					*FString::Join(Verdicts, TEXT("; ")), *Result);
			}
			if (!Md.IsEmpty())
			{
				const FString MdPath = FPaths::ChangeExtension(CsvPath, TEXT("md"));
				FFileHelper::SaveStringToFile(Md, *MdPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
				UE_LOG(LogLyraTunerPIEDriver, Log, TEXT("[PIERun] compare %s\n%s"), GLastRun.Compare.bPass ? TEXT("PASS") : TEXT("MISMATCH"), *Md);
			}
			UE_LOG(LogLyraTunerPIEDriver, Log, TEXT("[PIERun] %s"), *GLastRun.Message);
			UE_LOG(LogLyraTunerPIEDriver, Log, TEXT("[PIERun] CSV %s"), *CsvPath);
			if (GEditor && GEditor->IsPlaySessionInProgress())
			{
				GEditor->RequestEndPlayMap();
			}
		}

		/**
		 * Spec.InstanceOverrides를 클라 무기(사격·탄퍼짐 계산 쪽)와 서버의 같은 무기 인스턴스에 넣는다.
		 * 클라에 못 넣으면 실패, 서버는 못 찾으면 메모만 남긴다(탄퍼짐은 사격하는 클라가 계산).
		 */
		bool ApplyInstanceOverrides(UObject* ClientWeapon)
		{
			if (Spec.InstanceOverrides.Num() == 0)
			{
				return true;
			}
			UWorld* ServerWorld = FindServerWorld();
			const APlayerController* ServerPC = ServerWorld ? ServerWorld->GetFirstPlayerController() : nullptr;
			UObject* ServerWeapon = ServerPC ? FindRangedWeapon(ServerPC->GetPawn(), WeaponFilter) : nullptr;
			for (const TPair<FString, double>& Pair : Spec.InstanceOverrides)
			{
				const TValueOrError<double, FString> ClientSet = SetInstanceNumber(ClientWeapon, Pair.Key, Pair.Value);
				if (ClientSet.HasError() || !FMath::IsNearlyEqual(ClientSet.GetValue(), Pair.Value, 1.0e-5))
				{
					AddInfo(FString::Printf(TEXT("override FAIL client %s: %s"), *Pair.Key,
						ClientSet.HasError() ? *ClientSet.GetError() : *FString::Printf(TEXT("read back %.6f"), ClientSet.GetValue())));
					return false;
				}
				const TValueOrError<double, FString> ServerSet = SetInstanceNumber(ServerWeapon, Pair.Key, Pair.Value);
				AddInfo(FString::Printf(TEXT("override %s = %.6f (client read back %.6f, server %s)"), *Pair.Key, Pair.Value, ClientSet.GetValue(),
					ServerSet.HasError() ? *ServerSet.GetError() : *FString::Printf(TEXT("read back %.6f"), ServerSet.GetValue())));
			}
			return true;
		}

		/**
		 * 사격 시작 시점의 카메라 위치·방향과, 카메라 정면 광선이 처음 맞는 지점(조준점)을 메모로 남긴다.
		 * 탄 추적은 카메라에서 시작하므로(추정) 벽 격자(1칸 = 1°)와 탄착점 분석의 기준 거리로 쓴다.
		 */
		void LogCameraAim(UWorld* World)
		{
			const APlayerCameraManager* Camera = PC.IsValid() ? PC->PlayerCameraManager.Get() : nullptr;
			if (!Camera || !World)
			{
				AddInfo(TEXT("camera not found"));
				return;
			}
			const FVector Loc = Camera->GetCameraLocation();
			const FRotator Rot = Camera->GetCameraRotation();
			bHaveCamera = true;
			CamLoc = Loc;
			CamFwd = Rot.Vector();
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(LyraTunerAimTrace), /*bTraceComplex*/ false, Pawn.Get());
			const bool bHit = World->LineTraceSingleByChannel(Hit, Loc, Loc + Rot.Vector() * 10000.0, ECC_Visibility, Params);
			AddInfo(FString::Printf(TEXT("camera loc (%.1f %.1f %.1f) rot (p %.2f y %.2f) aim %s (%.1f %.1f %.1f) dist %.1f"),
				Loc.X, Loc.Y, Loc.Z, Rot.Pitch, Rot.Yaw,
				bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("none"),
				Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z, bHit ? Hit.Distance : -1.0));
		}

		/** 이번 연사(마지막 VolleyStartFrames 이후)의 사격 수. */
		UTunerCombatSubsystem* GetCombatSubsystem() const
		{
			const APlayerController* Controller = PC.Get();
			const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
			return LocalPlayer ? LocalPlayer->GetSubsystem<UTunerCombatSubsystem>() : nullptr;
		}

		/** 점사 중 교체: 서버 퀵바 0번(시작 무기)으로. 이후 발 수는 subsystem 커밋 기록으로 센다. */
		void SwapToStartWeapon()
		{
			const UTunerCombatSubsystem* Combat = GetCombatSubsystem();
			SwapEventIndex = Combat ? Combat->GetBurstEvents().Num() : 0;
			const TValueOrError<void, FString> Swapped = SetActiveSlotOnServer(0);
			bSwapped = true;
			AddInfo(FString::Printf(TEXT("swap to slot 0 after %d shots: %s"), Spec.SwapAfterShot,
				Swapped.HasError() ? *Swapped.GetError() : TEXT("ok")));
		}

		/** 이번 연사 발 수. 교체 뒤에는 교체 전 발 수 + subsystem 커밋 기록(새 무기의 발). */
		int32 CountFireShots() const
		{
			if (!bSwapped)
			{
				return CountVolleyShots();
			}
			int32 After = 0;
			if (const UTunerCombatSubsystem* Combat = GetCombatSubsystem())
			{
				const TArray<FTunerBurstEvent>& Events = Combat->GetBurstEvents();
				for (int32 i = SwapEventIndex; i < Events.Num(); ++i)
				{
					After += Events[i].Type == ETunerBurstEventType::Shot ? 1 : 0;
				}
			}
			return Spec.SwapAfterShot + After;
		}

		/**
		 * 점사 비교(v0.7 S5): 무기 프로필 점사가 켜져 있으면 클라 subsystem 점사 기록을 점사 시뮬과 비교해 GLastRun에 넣는다.
		 * @return 점사가 켜진 무기였는지(탄퍼짐 비교를 건너뛸지).
		 */
		bool CompareBurstRun(TConstArrayView<FTunerBurstEvent> Events)
		{
			const TValueOrError<const UTunerCombatProfile*, FString> Profile = RecoilInternal::FindProfileForClassPath(WeaponClassPath);
			if (Profile.HasError() || !Profile.GetValue()->ToBurstParams().IsEnabled())
			{
				return false;
			}
			const FTunerBurstParams Params = Profile.GetValue()->ToBurstParams();
			const FName WeaponId = Spread::FindWeaponForObjectPath(WeaponClassPath);
			const TValueOrError<FTunerRecoilReport, FString> Sim = Recoil::SimulateWeapon(WeaponId, Params.BurstCount, 0.0);
			if (Sim.HasError())
			{
				AddInfo(FString::Printf(TEXT("burst compare skipped: %s"), *Sim.GetError()));
				return true;
			}
			const double Dt = Spec.FixedFps > 0.0 ? 1.0 / Spec.FixedFps : 1.0 / 60.0;
			GLastRun.BurstCompare = CompareBurst(Events, Params, Sim.GetValue().Result.BurstShotIntervalSecs, Sim.GetValue().Result.BurstCycleTimeSecs, Dt,
				/*bRequireFullBurst*/ Spec.SwapAfterShot == 0);
			GLastRun.bBurstCompared = true;
			const FTunerPIEBurstReport& R = GLastRun.BurstCompare;
			AddInfo(FString::Printf(TEXT("burst %s: full bursts %d timing %s, resets %d, blocked residue %d, next shot after reset %s"),
				R.bPass ? TEXT("PASS") : TEXT("MISMATCH"), R.FullBurstCount, R.bTimingPass ? TEXT("ok") : TEXT("ng"), R.Resets.Num(), R.ResidueCount,
				R.bResetPass ? TEXT("yes") : TEXT("no")));
			return true;
		}

		int32 CountVolleyShots() const
		{
			const FTunerPIESpreadLog& Log = Logger.GetLog();
			const int64 Begin = Log.VolleyStartFrames.Num() > 0 ? Log.VolleyStartFrames.Last() : Log.FireStartFrame;
			return Algo::CountIf(Log.Shots, [Begin](const FTunerPIEShot& S) { return S.bIsFire && S.State.Frame >= Begin; });
		}

		/** 연사 VolleyNumber(1부터)를 잘라 시뮬과 비교해 GLastRun.VolleyCompares에 넣는다. */
		void CompareVolley(int32 VolleyNumber)
		{
			const FTunerPIESpreadLog Slice = SliceVolley(Logger.GetLog(), VolleyNumber - 1);
			TValueOrError<FTunerPIECompareReport, FString> Compared = CompareWithSim(Slice, Spec.bAim, Spec.bTapFire, Spec.InstanceOverrides);
			if (Compared.HasError())
			{
				AddInfo(FString::Printf(TEXT("volley %d compare FAIL %s"), VolleyNumber, *Compared.GetError()));
				return;
			}
			const FTunerPIECompareReport& R = GLastRun.VolleyCompares.Add_GetRef(Compared.StealValue());
			AddInfo(FString::Printf(TEXT("volley %d compare %s, mult %.4f, last final %.3f deg"), VolleyNumber,
				R.bPass ? TEXT("PASS") : TEXT("MISMATCH"), R.MeasuredMultiplier, R.Rows.Num() > 0 ? R.Rows.Last().MeasuredFinal : 0.0));
			CompareRecoilVolley(VolleyNumber, Slice);
		}

		/**
		 * 연사 하나를 반동 시뮬과 비교해 GLastRun.RecoilCompares에 넣는다(v0.7 S4). 프로필 값은 지금(연사 끝) 읽는다
		 * -> 대기 중 승인하면 다음 연사는 새 값으로 예측. 프로필 없는 무기는 메모만 남기고 건너뛴다.
		 */
		void CompareRecoilVolley(int32 VolleyNumber, const FTunerPIESpreadLog& Slice)
		{
			// 반동을 끈 실행(측정 격리)은 반동 비교 대상이 아니다(비교하면 킥 0과 시뮬 킥의 차이가 불일치로 보인다).
			if (Spec.bDisableCombat)
			{
				AddInfo(FString::Printf(TEXT("volley %d recoil compare skipped: combat disabled (isolation)"), VolleyNumber));
				return;
			}
			const TValueOrError<TPair<FTunerRecoilParams, FString>, FString> Params = LoadRecoilParamsForClass(WeaponClassPath);
			if (Params.HasError())
			{
				AddInfo(FString::Printf(TEXT("volley %d recoil compare skipped: %s"), VolleyNumber, *Params.GetError()));
				return;
			}
			TValueOrError<FTunerPIERecoilReport, FString> Compared = CompareRecoil(Slice, Params.GetValue().Key, Params.GetValue().Value, VolleyNumber);
			if (Compared.HasError())
			{
				AddInfo(FString::Printf(TEXT("volley %d recoil compare FAIL %s"), VolleyNumber, *Compared.GetError()));
				return;
			}
			const FTunerPIERecoilReport& R = GLastRun.RecoilCompares.Add_GetRef(Compared.StealValue());
			AddInfo(FString::Printf(TEXT("volley %d recoil %s: shots max err %.5f deg (server %s %d), traj %.5f, first kick sim %.4f pie %.4f, recovery sim %.4fs pie %.4fs residual %.5f"),
				VolleyNumber, R.bPass ? TEXT("PASS") : TEXT("MISMATCH"), R.MaxShotErrorDeg, R.bServerCompared ? TEXT("yes") : TEXT("no"), R.ServerShotCount,
				R.MaxTrajectoryErrorDeg, R.SimFirstKickDeg, R.MeasuredFirstKickDeg, R.SimRecoverySecs, R.MeasuredRecoverySecs, R.ResidualPitchDeg));
		}

		/** 데디 서버의 같은 플레이어 ASC 사격 활성화를 기록한다(서버 조준 비교). 못 찾으면 메모만. */
		void BindServerRecord()
		{
			UWorld* ServerWorld = FindServerWorld();
			APlayerController* ServerPC = ServerWorld ? ServerWorld->GetFirstPlayerController() : nullptr;
			APawn* ServerPawn = ServerPC ? ServerPC->GetPawn() : nullptr;
			UAbilitySystemComponent* ServerASC = ServerPawn ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(ServerPawn) : nullptr;
			if (!ServerASC)
			{
				AddInfo(TEXT("server ASC not found; server aim not recorded"));
				return;
			}
			Logger.StartServer(ServerASC, ServerPC);
		}

		/** 표시 스탯 현재 값: 반동 스탯은 프로필 에셋(런타임이 커밋마다 읽는 값), 그 밖은 PIE 무기 인스턴스. */
		TValueOrError<double, FString> ReadDisplayValue() const
		{
			if (!DisplayDesc)
			{
				return MakeError(TEXT("no display stat"));
			}
			if (DisplayDesc->AccessorType == Recoil::GetAccessorType())
			{
				return ReadStat(DisplayDesc->StatId);
			}
			if (!Weapon.IsValid())
			{
				return MakeError(TEXT("weapon not found"));
			}
			return ReadStatOnObject(Weapon.Get(), *DisplayDesc);
		}

		/**
		 * 연사 시작 때 반동 예측 조준 궤적(발마다 킥 직전 조준)을 벽에 옅은 연사 색 점선으로 그린다(v0.7 S4, 영상용).
		 * 발사 간격은 사격 GA FireDelayTimeSecs(탄퍼짐 시뮬과 같은 값)의 (ceil+1)프레임 모델(내부 조사 노트 "PIE 실측"), 고정 fps일 때만.
		 * 카메라 위치는 연사 시작 값으로 고정(3인칭 카메라가 pitch에 따라 조금 움직이는 것은 무시, 근사).
		 */
		void DrawPredictedAim(UWorld* World)
		{
			// 반동을 끈 실행(측정 격리)에는 반동 예측선을 그리지 않는다.
			if (!World || !bHaveCamera || Spec.FixedFps <= 0.0 || !PC.IsValid() || WeaponFilter.IsEmpty() || Spec.bDisableCombat)
			{
				return;
			}
			const TValueOrError<TPair<FTunerRecoilParams, FString>, FString> Params = LoadRecoilParamsForClass(WeaponClassPath);
			if (Params.HasError())
			{
				return; // 전투 프로필 없는 무기
			}
			const TValueOrError<FTunerSpreadParams, FString> Spread = Spread::ReadSpreadParams(FName(*WeaponFilter));
			if (Spread.HasError())
			{
				AddInfo(FString::Printf(TEXT("predicted aim skipped: %s"), *Spread.GetError()));
				return;
			}
			const double Dt = 1.0 / Spec.FixedFps;
			const double Interval = (FMath::CeilToDouble(Spread.GetValue().FireDelayTimeSecs / Dt - 1.0e-6) + 1.0) * Dt;
			const TArray<FVector2D> Offsets = PredictPreShotOffsets(Params.GetValue().Key, Spec.ShotCount, Interval, Dt);
			const FRotator Base = PC->GetControlRotation();
			const FColor Color = PredictedColors[FMath::Clamp(Volley - 1, 0, 1)];
			FCollisionQueryParams Query(SCENE_QUERY_STAT(LyraTunerPredictedAim), /*bTraceComplex*/ false, Pawn.Get());
			TOptional<FVector> Prev;
			for (const FVector2D& Offset : Offsets)
			{
				const FRotator Aim(Base.Pitch + Offset.X, Base.Yaw + Offset.Y, 0.0);
				FHitResult Hit;
				if (!World->LineTraceSingleByChannel(Hit, CamLoc, CamLoc + Aim.Vector() * 10000.0, ECC_Visibility, Query))
				{
					continue;
				}
				const FVector Point = Hit.ImpactPoint + (CamLoc - Hit.ImpactPoint).GetSafeNormal() * ImpactMarkerLift;
				DrawDebugPoint(World, Point, PredictedPointSize, Color, /*bPersistentLines*/ true, -1.0f, SDPG_World);
				if (Prev)
				{
					DrawDebugLine(World, *Prev, Point, Color, /*bPersistentLines*/ true, -1.0f, SDPG_World, PredictedLineThickness);
				}
				Prev = Point;
			}
			AddInfo(FString::Printf(TEXT("predicted aim drawn: %d shots interval %.4fs, last offset pitch %.4f yaw %.4f (%s)"),
				Offsets.Num(), Interval, Offsets.Num() > 0 ? Offsets.Last().X : 0.0, Offsets.Num() > 0 ? Offsets.Last().Y : 0.0, *Params.GetValue().Value));
		}

		/** 실행 중에만 Lyra 탄착 디버그 점을 켠다(값 > 0). 반경(=점 크기·수명)은 그대로 두고 그 값으로 점을 찾는다. */
		void ApplyHitCVars()
		{
			IConsoleVariable* Duration = IConsoleManager::Get().FindConsoleVariable(HitDurationCVar);
			IConsoleVariable* Radius = IConsoleManager::Get().FindConsoleVariable(HitRadiusCVar);
			if (!Duration || !Radius)
			{
				AddInfo(TEXT("hit cvars not found; impacts not recorded"));
				return;
			}
			PrevHitDuration = Duration->GetFloat();
			LyraHitRadius = Radius->GetFloat();
			Duration->Set(1.0f, ECVF_SetByCode);
			bHitCVarsApplied = true;
		}

		/** 측정 격리: 실행 중에만 반동·점사를 끈다(런타임 콘솔 변수, TunerCombatSubsystem.cpp). */
		void ApplyCombatCVar()
		{
			IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("lyratuner.Combat.Enable"));
			if (!Enable)
			{
				AddInfo(TEXT("isolation: lyratuner.Combat.Enable not found; combat not disabled"));
				return;
			}
			PrevCombatEnable = Enable->GetInt();
			Enable->Set(0, ECVF_SetByCode);
			bCombatCVarApplied = true;
		}

		void RestoreCombatCVar()
		{
			if (!bCombatCVarApplied)
			{
				return;
			}
			if (IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("lyratuner.Combat.Enable")))
			{
				Enable->Set(PrevCombatEnable, ECVF_SetByCode);
			}
			bCombatCVarApplied = false;
		}

		void RestoreHitCVars()
		{
			if (!bHitCVarsApplied)
			{
				return;
			}
			if (IConsoleVariable* Duration = IConsoleManager::Get().FindConsoleVariable(HitDurationCVar))
			{
				Duration->Set(PrevHitDuration, ECVF_SetByCode);
			}
			bHitCVarsApplied = false;
		}

		/**
		 * 클라 월드 디버그 배처에서 Lyra 탄착 점(빨강, 크기 = 반경)을 찾아 새 것만 기록하고, 연사 색의 영구 점을 그린다.
		 * Lyra 점은 수명이 있어 WorldPersistent 배처에 들어간다(DrawDebugHelpers.cpp GetDebugLineBatcher).
		 */
		void ScanImpacts(UWorld* World)
		{
			ULineBatchComponent* Batcher = bHitCVarsApplied ? World->GetLineBatcher(UWorld::ELineBatcherType::WorldPersistent) : nullptr;
			if (!Batcher)
			{
				return;
			}
			const FLinearColor LyraRed = FColor::Red.ReinterpretAsLinear();
			TArray<FVector> NewPoints;
			for (const FBatchedPoint& P : Batcher->BatchedPoints)
			{
				if (P.Color.Equals(LyraRed, 1.0e-3f) && FMath::IsNearlyEqual(P.PointSize, LyraHitRadius, 1.0e-3f)
					&& !SeenImpacts.ContainsByPredicate([&P](const FVector& V) { return V.Equals(P.Position, 0.01); }))
				{
					NewPoints.Add(P.Position);
				}
			}
			// 배처 배열을 돌면서 그리면 같은 배열에 추가되므로, 다 모은 뒤 그린다.
			const FColor Color = VolleyColors[FMath::Clamp(Volley - 1, 0, 1)];
			for (const FVector& Pos : NewPoints)
			{
				SeenImpacts.Add(Pos);
				FTunerPIEImpact Impact;
				Impact.Frame = static_cast<int64>(GFrameCounter);
				Impact.Volley = Volley;
				Impact.Position = Pos;
				Impact.OffsetDeg = bHaveCamera ? ImpactOffsetDeg(CamLoc, CamFwd, Pos) : -1.0;
				Logger.AddImpact(Impact);
				// 벽 표면과 같은 깊이면 가려지므로(12-05 PIE에서 안 보임) 카메라 쪽으로 조금 띄워 그린다.
				const FVector Toward = bHaveCamera ? (CamLoc - Pos).GetSafeNormal() : FVector::ZeroVector;
				DrawDebugPoint(World, Pos + Toward * ImpactMarkerLift, ImpactMarkerSize, Color, /*bPersistentLines*/ true, -1.0f, SDPG_World);
			}
		}

		/** PIE 화면 왼쪽 위 표시(영문: 화면 디버그 폰트에 한글이 없을 수 있음). 매 프레임 같은 키로 덮어쓴다. */
		void UpdateHud()
		{
			if (!GEngine)
			{
				return;
			}
			TArray<TPair<FColor, FString>> Lines;
			Lines.Emplace(FColor::White, FString::Printf(TEXT("LyraTuner | %s %s %d shots | volley %d/%d %s"),
				*WeaponFilter, Spec.bAim ? TEXT("ADS") : TEXT("hip"), Spec.ShotCount, FMath::Max(Volley, 1), Spec.VolleyCount, StepName(Step)));
			if (DisplayDesc && Weapon.IsValid())
			{
				const TValueOrError<double, FString> Now = ReadDisplayValue();
				const FString Name = DisplayDesc->DisplayName.ToString();
				if (Now.HasError())
				{
					Lines.Emplace(FColor::Red, FString::Printf(TEXT("%s: read failed"), *Name));
				}
				else if (InitialDisplayValue.IsSet() && !FMath::IsNearlyEqual(*InitialDisplayValue, Now.GetValue(), 1.0e-5))
				{
					Lines.Emplace(FColor::Yellow, FString::Printf(TEXT("%s = %.3f -> %.3f (applied in PIE)"), *Name, *InitialDisplayValue, Now.GetValue()));
				}
				else
				{
					Lines.Emplace(FColor::White, FString::Printf(TEXT("%s = %.3f"), *Name, Now.GetValue()));
				}
			}
			if (Spec.bMarkImpacts)
			{
				for (const FTunerPIEVolleyImpacts& V : SummarizeImpacts(Logger.GetLog()))
				{
					Lines.Emplace(VolleyColors[FMath::Clamp(V.Volley - 1, 0, 1)], FString::Printf(TEXT("volley %d (%s): %d hits, spread from aim mean %.2f deg, max %.2f deg"),
						V.Volley, VolleyColorNames[FMath::Clamp(V.Volley - 1, 0, 1)], V.ImpactCount, V.MeanOffsetDeg, V.MaxOffsetDeg));
				}
			}
			if (Spec.bKillCheck)
			{
				// 데미지는 GE 에셋 값(명중마다 GE 사양을 새로 만들 때 읽힘)을 그대로 보여 준다.
				FString DamageText = TEXT("?");
				if (!DamageStatId.IsNone())
				{
					const TValueOrError<double, FString> AssetDamage = ReadStat(DamageStatId);
					if (AssetDamage.HasValue())
					{
						DamageText = FString::Printf(TEXT("%.2f"), AssetDamage.GetValue());
					}
				}
				const int32 CurrentVolley = FMath::Max(Volley, 1);
				const int32 VolleyHits = Algo::CountIf(Logger.GetLog().DamageHits, [CurrentVolley](const FTunerPIEDamageHit& H) { return H.Volley == CurrentVolley; });
				Lines.Emplace(FColor::White, FString::Printf(TEXT("damage (asset) = %s | target hp %.1f / %.1f | volley hits %d%s"),
					*DamageText,
					TargetHealth, TargetMaxHealth, VolleyHits, bTargetKilledThisVolley ? TEXT(" | KILLED") : TEXT("")));
				for (const FTunerPIEKillVolley& V : GLastRun.KillVolleys)
				{
					Lines.Emplace(V.bPass ? FColor::Green : FColor::Red, FString::Printf(TEXT("volley %d: killed in %d hits (predicted %d), dmg %.2f"),
						V.Volley, V.HitsToKill, V.PredictedShotsToKill, V.MeasuredDamage));
				}
			}
			for (const FTunerPIERecoilReport& R : GLastRun.RecoilCompares)
			{
				Lines.Emplace(R.bPass ? FColor::Green : FColor::Red, FString::Printf(TEXT("volley %d recoil: sim = client%s, max diff %.4f deg, first kick %.3f deg, recovered in %.2fs"),
					R.Volley, R.bServerCompared ? TEXT(" = server") : TEXT(""), R.MaxShotErrorDeg, R.MeasuredFirstKickDeg, R.MeasuredRecoverySecs));
			}
			if (Step == EStep::Hold)
			{
				Lines.Emplace(FColor::Green, TEXT("waiting: approve the change, then continue"));
			}
			// 화면 메시지(AddOnScreenDebugMessage) 대신 디버그 그리기 서비스로 그린다.
			// 녹화 때 DisableAllScreenMessages로 엔진 경고만 숨기고 이 표시는 남기기 위함(GameViewportClient.cpp:2198).
			Lines.SetNum(FMath::Min(Lines.Num(), HudLines));
			HudText = MoveTemp(Lines);
			if (!HudDrawHandle.IsValid())
			{
				HudDrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateRaw(this, &FRunner::DrawHud));
			}
		}

		/** 게임 뷰포트(PIE 창)마다 HUD 뒤에 불린다. 왼쪽 위에 그림자 있는 글자로 줄을 그린다. */
		void DrawHud(UCanvas* Canvas, APlayerController* ViewPC)
		{
			if (!Canvas || !ViewPC || HudText.IsEmpty())
			{
				return;
			}
			UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
			if (!Font)
			{
				return;
			}
			const FFontRenderInfo RenderInfo = Canvas->CreateFontRenderInfo(/*bClipText*/ false, /*bEnableShadow*/ true);
			const float X = 30.0f;
			float Y = 40.0f;
			for (const TPair<FColor, FString>& Line : HudText)
			{
				Canvas->SetDrawColor(Line.Key);
				Y += Canvas->DrawText(Font, Line.Value, X, Y, HudTextScale, HudTextScale, RenderInfo);
			}
		}

		void ClearHud()
		{
			if (HudDrawHandle.IsValid())
			{
				UDebugDrawService::Unregister(HudDrawHandle);
				HudDrawHandle.Reset();
			}
			HudText.Reset();
		}

		// HUD 표시 줄(UpdateHud가 매 프레임 채움)과 그리기 서비스 등록 핸들.
		TArray<TPair<FColor, FString>> HudText;
		FDelegateHandle HudDrawHandle;

		~FRunner()
		{
			// 실행이 중간에 끊겨도 this를 가리키는 delegate가 남지 않게 한다.
			ClearHud();
		}

		/**
		 * 처치 확인(서버 월드, 매 프레임): 시작 지점 정면에 표적 위치를 정하고, 봇 폰이 새로 보이면 그 위치로 옮겨
		 * AI를 멈추고 체력 콜백을 건다. 밀려나면 다시 옮긴다. 폰이 오래 없으면(리스폰 실패) 표적 위치에 직접 재시작한다.
		 */
		void TickServerTarget(UWorld* World)
		{
			const double Now = World->GetTimeSeconds();
			if (!bHaveTargetTransform)
			{
				for (TActorIterator<APlayerStart> It(World); It; ++It)
				{
					const float Yaw = It->GetActorRotation().Yaw;
					const FVector Location = It->GetActorLocation() + FRotator(0.0, Yaw, 0.0).Vector() * (Spec.TargetDistanceMeters * 100.0);
					TargetTransform = FTransform(FRotator(0.0, Yaw + 180.0, 0.0), Location);
					bHaveTargetTransform = true;
					AddInfo(FString::Printf(TEXT("target spot (%.1f %.1f %.1f) = %s + %.2fm forward"),
						Location.X, Location.Y, Location.Z, *It->GetName(), Spec.TargetDistanceMeters));
					break;
				}
				if (!bHaveTargetTransform)
				{
					return;
				}
			}
			if (!TargetController.IsValid())
			{
				for (FConstControllerIterator It = World->GetControllerIterator(); It; ++It)
				{
					if (AAIController* AI = Cast<AAIController>(It->Get()))
					{
						TargetController = AI;
						AddInfo(FString::Printf(TEXT("target controller %s"), *AI->GetName()));
						break;
					}
				}
				if (!TargetController.IsValid())
				{
					return;
				}
			}

			APawn* BotPawn = TargetController->GetPawn();
			if (!BotPawn)
			{
				if (TargetMissingSince < 0.0)
				{
					TargetMissingSince = Now;
					AddInfo(TEXT("target pawn gone (waiting respawn)"));
				}
				else if (!bRestartRequested && Now - TargetMissingSince > TargetRespawnFallbackSecs)
				{
					if (AGameModeBase* GameMode = World->GetAuthGameMode())
					{
						bRestartRequested = true;
						GameMode->RestartPlayerAtTransform(TargetController.Get(), TargetTransform);
						AddInfo(TEXT("target respawn fallback: RestartPlayerAtTransform"));
					}
				}
				return;
			}
			TargetMissingSince = -1.0;

			if (BotPawn != TargetPawn.Get())
			{
				TargetPawn = BotPawn;
				bRestartRequested = false;
				const bool bMoved = BotPawn->TeleportTo(TargetTransform.GetLocation(), TargetTransform.Rotator());
				TargetPlacedFrame = GFrameCounter;
				BindTargetHealth(BotPawn);
				AddInfo(FString::Printf(TEXT("target pawn %s placed %s"), *BotPawn->GetName(), bMoved ? TEXT("ok") : TEXT("FAIL")));
			}

			// AI는 빙의 직후 행동 트리를 다시 켤 수 있어 매 프레임 확인해 멈춘다.
			if (AAIController* AI = Cast<AAIController>(TargetController.Get()))
			{
				UBrainComponent* Brain = AI->GetBrainComponent();
				if (Brain && Brain->IsRunning())
				{
					Brain->StopLogic(TEXT("LyraTuner kill check"));
					AI->StopMovement();
					AddInfo(TEXT("target AI stopped"));
				}
			}

			if (UAbilitySystemComponent* TargetAbilities = TargetASC.Get())
			{
				TargetHealth = TargetAbilities->GetNumericAttribute(HealthAttr);
				TargetMaxHealth = TargetAbilities->GetNumericAttribute(MaxHealthAttr);
			}
			// 살아 있는데 밀려났으면 다시 세운다(사격 중에는 옮기지 않음).
			const bool bFiring = Step == EStep::Fire || Step == EStep::Observe;
			if (!bFiring && TargetHealth > 0.0
				&& FVector::Dist2D(BotPawn->GetActorLocation(), TargetTransform.GetLocation()) > TargetDriftCm)
			{
				BotPawn->TeleportTo(TargetTransform.GetLocation(), TargetTransform.Rotator());
				TargetPlacedFrame = GFrameCounter;
				AddInfo(TEXT("target drifted, re-placed"));
			}
		}

		/** 표적 ASC의 Health 변경 콜백을 건다(ASC가 바뀌었을 때만). */
		void BindTargetHealth(APawn* BotPawn)
		{
			UAbilitySystemComponent* NewASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(BotPawn);
			if (!NewASC || NewASC == TargetASC.Get())
			{
				if (!NewASC)
				{
					AddInfo(TEXT("target ASC not found"));
				}
				return;
			}
			UnbindTargetHealth();
			if (!HealthAttr.IsValid())
			{
				UClass* HealthSetClass = FindObject<UClass>(nullptr, TEXT("/Script/LyraGame.LyraHealthSet"));
				HealthAttr = FGameplayAttribute(HealthSetClass ? FindFProperty<FProperty>(HealthSetClass, TEXT("Health")) : nullptr);
				MaxHealthAttr = FGameplayAttribute(HealthSetClass ? FindFProperty<FProperty>(HealthSetClass, TEXT("MaxHealth")) : nullptr);
			}
			if (!HealthAttr.IsValid() || !MaxHealthAttr.IsValid())
			{
				AddInfo(TEXT("LyraHealthSet Health/MaxHealth not found"));
				return;
			}
			TargetASC = NewASC;
			TargetHealthHandle = NewASC->GetGameplayAttributeValueChangeDelegate(HealthAttr).AddRaw(this, &FRunner::OnTargetHealthChanged);
			AddInfo(FString::Printf(TEXT("target ASC %s health %.2f / %.2f"), *NewASC->GetName(),
				NewASC->GetNumericAttribute(HealthAttr), NewASC->GetNumericAttribute(MaxHealthAttr)));
		}

		void UnbindTargetHealth()
		{
			if (UAbilitySystemComponent* Old = TargetASC.Get(); Old && TargetHealthHandle.IsValid())
			{
				Old->GetGameplayAttributeValueChangeDelegate(HealthAttr).Remove(TargetHealthHandle);
			}
			TargetHealthHandle.Reset();
			TargetASC.Reset();
		}

		/** 표적 체력 변경(서버). 사격 중 감소만 명중으로 기록한다. */
		void OnTargetHealthChanged(const FOnAttributeChangeData& Data)
		{
			const double MaxHealth = TargetASC.IsValid() ? TargetASC->GetNumericAttribute(MaxHealthAttr) : 0.0;
			if (Data.NewValue >= Data.OldValue)
			{
				AddInfo(FString::Printf(TEXT("target health %.2f -> %.2f (max %.2f)"), Data.OldValue, Data.NewValue, MaxHealth));
				return;
			}
			if (Step != EStep::Fire && Step != EStep::Observe)
			{
				AddInfo(FString::Printf(TEXT("target damaged outside volley %.2f -> %.2f"), Data.OldValue, Data.NewValue));
				return;
			}
			FTunerPIEDamageHit Hit;
			Hit.Frame = static_cast<int64>(GFrameCounter);
			Hit.Volley = Volley;
			Hit.HealthBefore = Data.OldValue;
			Hit.HealthAfter = Data.NewValue;
			Hit.MaxHealth = MaxHealth;
			Logger.AddDamageHit(Hit);
			if (Data.NewValue <= 0.0f && !bTargetKilledThisVolley)
			{
				bTargetKilledThisVolley = true;
				AddInfo(FString::Printf(TEXT("target killed (volley %d)"), Volley));
			}
		}

		/**
		 * 표적이 스폰 무적 중인지. Lyra GE_SpawnIn이 Gameplay.DamageImmunity를 붙이고 LyraHealthSet.cpp:82가 그 동안 데미지를 막는다.
		 * LyraGame에 의존하지 않도록 태그는 이름으로 찾는다(없으면 무적 없음으로 본다).
		 */
		bool IsTargetDamageImmune() const
		{
			const FGameplayTag ImmunityTag = FGameplayTag::RequestGameplayTag(TEXT("Gameplay.DamageImmunity"), /*ErrorIfNotFound*/ false);
			return ImmunityTag.IsValid() && TargetASC.IsValid() && TargetASC->HasMatchingGameplayTag(ImmunityTag);
		}

		/** 표적이 배치 후 안착했고 체력이 가득이며 스폰 무적이 끝났는지. */
		bool IsTargetReady() const
		{
			return TargetPawn.IsValid() && TargetASC.IsValid() && TargetMaxHealth > 0.0
				&& FMath::IsNearlyEqual(TargetHealth, TargetMaxHealth, 1.0e-3)
				&& GFrameCounter - TargetPlacedFrame >= static_cast<uint64>(TargetSettleFrames)
				&& !IsTargetDamageImmune();
		}

		/** 클라 시선을 표적 가슴으로 돌린다(카메라 위치가 시선에 따라 움직이므로 조준 단계 동안 매 프레임). */
		void AimAtTarget()
		{
			const APawn* Target = TargetPawn.Get();
			APlayerController* Controller = PC.Get();
			const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
			if (!Target || !Camera)
			{
				return;
			}
			const FVector Chest = Target->GetActorLocation() + FVector(0.0, 0.0, TargetChestOffsetZ);
			const FVector Delta = Chest - Camera->GetCameraLocation();
			TargetCamDistanceM = Delta.Size() / 100.0;
			Controller->SetControlRotation(Delta.Rotation());
		}

		/** 연사 VolleyNumber의 처치 기록을 그 시점 에셋 값의 GetShotsToKill과 비교해 GLastRun.KillVolleys에 넣는다. */
		void EvaluateKill(int32 VolleyNumber, int32 ShotsFired)
		{
			FTunerKillScenario Scenario;  // 대상 체력 100(Lyra 기본), 몸통
			Scenario.DistanceMeters = TargetCamDistanceM;
			Scenario.bWeakSpot = false;
			const TValueOrError<FTunerKillReport, FString> Predicted = Damage::GetShotsToKill(FName(*WeaponFilter), Scenario);
			if (Predicted.HasError())
			{
				FTunerPIEKillVolley& V = GLastRun.KillVolleys.AddDefaulted_GetRef();
				V.Volley = VolleyNumber;
				V.Verdict = FString::Printf(TEXT("예측 실패: %s"), *Predicted.GetError());
				AddInfo(V.Verdict);
				return;
			}
			const FTunerPIEKillVolley& V = GLastRun.KillVolleys.Add_GetRef(EvaluateKillVolley(Logger.GetLog().DamageHits, VolleyNumber, ShotsFired,
				Predicted.GetValue().Result, Scenario.TargetHealth));
			AddInfo(FString::Printf(TEXT("volley %d kill %s: %s (dist %.2fm)"), VolleyNumber, V.bPass ? TEXT("PASS") : TEXT("FAIL"), *V.Verdict, TargetCamDistanceM));
		}

		/**
		 * 고정 프레임레이트를 켠다(UEngine::bUseFixedFrameRate). 이전 값은 RestoreFixedStep에서 되돌린다.
		 * FApp 고정 타임스텝은 프레임 상한 대기를 건너뛰어(UnrealEngine.cpp:3015-3023) 게임 시간이 렌더 속도를 따라
		 * 빨리감기·슬로모션이 됐다(12-06). 고정 프레임레이트는 1/FixedFps까지 기다리고, 못 따라가면 실제 시간보다
		 * 늦어질 뿐 dt는 1/FixedFps로 둔다(UnrealEngine.cpp:3129-3147). 상한이 에디터 백그라운드 3fps보다 우선(:3059).
		 */
		void ApplyFixedStep()
		{
			if (Spec.FixedFps <= 0.0 || !GEngine)
			{
				return;
			}
			bPrevUseFixedTimeStep = GEngine->bUseFixedFrameRate;
			PrevFixedDeltaTime = GEngine->FixedFrameRate;
			GEngine->FixedFrameRate = static_cast<float>(Spec.FixedFps);
			GEngine->bUseFixedFrameRate = true;
			bFixedStepApplied = true;
		}

		void RestoreFixedStep()
		{
			if (!bFixedStepApplied || !GEngine)
			{
				return;
			}
			GEngine->FixedFrameRate = static_cast<float>(PrevFixedDeltaTime);
			GEngine->bUseFixedFrameRate = bPrevUseFixedTimeStep;
			bFixedStepApplied = false;
		}

		/**
		 * 실행 중에만 에디터 "Use Less CPU when in Background"(UEditorPerformanceSettings::bThrottleCPUWhenNotForeground)를
		 * 메모리에서 끈다(설정 파일에 저장 안 함). PIE 창이 포커스를 잃어도 프레임이 떨어지지 않게(EditorEngine.cpp:5332).
		 */
		void ApplyNoBackgroundThrottle()
		{
			UEditorPerformanceSettings* Perf = GetMutableDefault<UEditorPerformanceSettings>();
			bPrevThrottleCPU = Perf->bThrottleCPUWhenNotForeground;
			Perf->bThrottleCPUWhenNotForeground = false;
			bThrottleApplied = true;
		}

		void RestoreBackgroundThrottle()
		{
			if (!bThrottleApplied)
			{
				return;
			}
			GetMutableDefault<UEditorPerformanceSettings>()->bThrottleCPUWhenNotForeground = bPrevThrottleCPU;
			bThrottleApplied = false;
		}

		/** 비동기 로딩·셰이더·에셋 컴파일이 끝났는지(첫 PIE는 이것들이 실제 시간으로 끝나 게임 프레임이 그사이 흘러감). */
		static bool IsLoadingIdle(int32& OutShaderJobs, int32& OutAssets)
		{
			OutShaderJobs = GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
			OutAssets = FAssetCompilingManager::Get().GetNumRemainingAssets();
			return !IsAsyncLoading() && OutShaderJobs == 0 && OutAssets == 0;
		}

		/**
		 * 검증 중에만 봇 수를 BotCount로(보통 0, 처치 확인은 표적 1) 덮어쓴다. Lyra 에디터용 개발자 설정(ULyraDeveloperSettings CDO)의
		 * bOverrideBotCount·OverrideNumPlayerBotsToSpawn을 메모리에서만 바꾼다(설정 파일에 저장 안 함).
		 * 근거: LyraBotCreationComponent.cpp:56-64(GIsEditor일 때 이 값으로 봇 수를 덮어씀).
		 */
		void ApplyNoBots(int32 BotCount)
		{
			UClass* SettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/LyraGame.LyraDeveloperSettings"));
			UObject* Settings = SettingsClass ? SettingsClass->GetDefaultObject() : nullptr;
			OverrideBotProp = Settings ? FindFProperty<FBoolProperty>(SettingsClass, TEXT("bOverrideBotCount")) : nullptr;
			NumBotsProp = Settings ? FindFProperty<FIntProperty>(SettingsClass, TEXT("OverrideNumPlayerBotsToSpawn")) : nullptr;
			if (!OverrideBotProp || !NumBotsProp)
			{
				AddInfo(TEXT("bot override not found; bots may spawn"));
				return;
			}
			DevSettings = Settings;
			bPrevOverrideBots = OverrideBotProp->GetPropertyValue_InContainer(Settings);
			PrevNumBots = NumBotsProp->GetPropertyValue_InContainer(Settings);
			OverrideBotProp->SetPropertyValue_InContainer(Settings, true);
			NumBotsProp->SetPropertyValue_InContainer(Settings, BotCount);
			bNoBotsApplied = true;
		}

		void RestoreBots()
		{
			if (!bNoBotsApplied || !DevSettings.IsValid())
			{
				return;
			}
			OverrideBotProp->SetPropertyValue_InContainer(DevSettings.Get(), bPrevOverrideBots);
			NumBotsProp->SetPropertyValue_InContainer(DevSettings.Get(), PrevNumBots);
			bNoBotsApplied = false;
		}

		/** 실제 시간 기준 상한과 PIE 외부 종료를 본다. false면 러너를 지운다. */
		bool TickWall()
		{
			if (Step == EStep::Done)
			{
				return false;
			}
			if (Step == EStep::Hold)
			{
				if (FPlatformTime::Seconds() - HoldWallStart > HoldMaxWallSecs)
				{
					Finish(TEXT("FAIL hold timeout (no ContinueSpreadRun)"));
				}
			}
			else if (FPlatformTime::Seconds() - WallStart > WallTimeoutSecs)
			{
				Finish(FString::Printf(TEXT("FAIL timeout at %s"), StepName(Step)));
			}
			else if (Step != EStep::WaitWorld && GEditor && !GEditor->IsPlaySessionInProgress())
			{
				Finish(TEXT("FAIL PIE ended"));
			}
			return Step != EStep::Done;
		}
	};

	TUniquePtr<FRunner> GActiveRunner;

	/** delay 확인(실행 2회 연달아) 상태. 일반 실행을 시작하면 Idle로 돌아간다. */
	struct FDelayCheck
	{
		ETunerPIERunState State = ETunerPIERunState::Idle;
		/** 1 = 기준 실행 중, 2 = 변경 실행 중. */
		int32 Stage = 0;
		double DelaySecs = 0.0;
		FTunerPIERunSpec OverrideSpec;
		FTunerPIESpreadLog BaseLog;
		FString BaseCsv;
		FString Message;
		FString ReportPath;
		FTunerPIEDelayCheckReport Report;
		FTSTicker::FDelegateHandle Ticker;
	};
	FDelayCheck GDelayCheck;

	TValueOrError<FString, FString> StartSpreadRunImpl(const FTunerPIERunSpec& Spec);

	void FailDelayCheck(const FString& Message)
	{
		GDelayCheck.State = ETunerPIERunState::Failed;
		GDelayCheck.Message = Message;
		UE_LOG(LogLyraTunerPIEDriver, Warning, TEXT("[DelayCheck] %s"), *Message);
	}

	/** 실행이 끝나고 PIE가 내려가면 다음 단계로. false면 티커를 지운다. */
	bool TickDelayCheck()
	{
		if (GDelayCheck.State != ETunerPIERunState::Running)
		{
			return false;
		}
		if (GActiveRunner.IsValid() || (GEditor && GEditor->IsPlaySessionInProgress()))
		{
			return true;
		}
		if (GLastRun.State != ETunerPIERunState::Succeeded)
		{
			FailDelayCheck(FString::Printf(TEXT("%d/2 실행 실패: %s"), GDelayCheck.Stage, *GLastRun.Message));
			return false;
		}
		if (GDelayCheck.Stage == 1)
		{
			GDelayCheck.BaseLog = GLastRun.Log;
			GDelayCheck.BaseCsv = GLastRun.CsvPath;
			// CSV 이름은 초 단위지만 기준 실행이 수십 초 걸리므로 겹치지 않는다.
			const TValueOrError<FString, FString> Started = StartSpreadRunImpl(GDelayCheck.OverrideSpec);
			if (Started.HasError())
			{
				FailDelayCheck(FString::Printf(TEXT("2/2 실행 시작 실패: %s"), *Started.GetError()));
				return false;
			}
			GDelayCheck.Stage = 2;
			return true;
		}

		TValueOrError<FTunerPIEDelayCheckReport, FString> Report = CompareDelayRuns(GDelayCheck.BaseLog, GLastRun.Log, GDelayCheck.DelaySecs, GDelayCheck.OverrideSpec.bAim);
		if (Report.HasError())
		{
			FailDelayCheck(FString::Printf(TEXT("비교 실패: %s"), *Report.GetError()));
			return false;
		}
		GDelayCheck.Report = Report.StealValue();
		GDelayCheck.Report.Markdown += FString::Printf(TEXT("\n기록: 기준 `%s`, 변경 `%s`\n"), *GDelayCheck.BaseCsv, *GLastRun.CsvPath);
		GDelayCheck.ReportPath = FPaths::GetPath(GLastRun.CsvPath) / FPaths::GetBaseFilename(GLastRun.CsvPath) + TEXT("_delaycheck.md");
		FFileHelper::SaveStringToFile(GDelayCheck.Report.Markdown, *GDelayCheck.ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		GDelayCheck.State = ETunerPIERunState::Succeeded;
		GDelayCheck.Message = FString::Printf(TEXT("delay 확인 %s: %s %.3fs → %.3fs, 회복 곡선 최대 heat 차이 %.6f (%d프레임), 실측 회복 %.4fs / %.4fs, 수정 가정 예측 %.4fs"),
			GDelayCheck.Report.bDelayIgnored ? TEXT("재현됨(delay 무시)") : TEXT("재현 안 됨"), *GDelayCheck.Report.WeaponId.ToString(),
			GDelayCheck.Report.BaseDelaySecs, GDelayCheck.Report.OverrideDelaySecs, GDelayCheck.Report.MaxRecoveryHeatDiff, GDelayCheck.Report.ComparedFrames,
			GDelayCheck.Report.BaseRecovery, GDelayCheck.Report.OverrideRecovery, GDelayCheck.Report.PredictedFixedRecovery);
		UE_LOG(LogLyraTunerPIEDriver, Log, TEXT("[DelayCheck] %s\n%s"), *GDelayCheck.Message, *GDelayCheck.Report.Markdown);
		return false;
	}
}

TValueOrError<FTunerPIERunSpec, FString> MakeRunSpec(FName WeaponId, int32 ShotCount, bool bAim)
{
	// 아이템 정의 경로: 시뮬레이터 무기 표(Lyra 무기 + 생성 무기, v0.6 S5).
	const FString ItemDef = Spread::GetItemDefClassPath(WeaponId);
	if (ItemDef.IsEmpty())
	{
		TArray<FString> Names;
		for (const FName Id : Spread::GetSupportedWeapons())
		{
			Names.Add(Id.ToString());
		}
		return MakeError(FString::Printf(TEXT("지원하지 않는 무기 %s (%s)"), *WeaponId.ToString(), *FString::Join(Names, TEXT(", "))));
	}
	if (ShotCount < 1 || ShotCount > 60)
	{
		return MakeError(TEXT("ShotCount는 1~60"));
	}
	FTunerPIERunSpec Spec;
	Spec.MapPath = TEXT("/LyraTuner/Maps/L_LyraTunerRange");
	Spec.ItemDefPath = ItemDef;
	Spec.ShotCount = ShotCount;
	Spec.bAim = bAim;
	Spec.FixedFps = 60.0;
	Spec.ObserveSecs = 3.0;
	// 권총 기반(생성 무기 포함)은 반자동이라 발마다 눌렀다 뗀다.
	Spec.bTapFire = (Spread::GetBaseWeapon(WeaponId) == TEXT("Pistol"));
	// 측정 격리 기본값: 탄퍼짐 측정이므로 반동·점사를 끈다. 반동·점사·처치 실행은 아래 Make*에서 바꾼다.
	Spec.bDisableCombat = true;
	// 창 크기를 지정하면 실행 중 엔진 화면 메시지(붉은 경고)를 끈다(ApplyQuietScreen). 모든 실행을 같은 화면으로 녹화할 수 있게.
	Spec.WindowSize = FIntPoint(1600, 900);
	return MakeValue(Spec);
}

static void IsolateSpreadOff(FTunerPIERunSpec& Spec)
{
	// 조준·정지 배율 0 -> 자세가 수렴하면 탄퍼짐 각도 0(Lyra 최종 배율 = 각 배율의 곱). PIE 인스턴스만 바꾸고 에셋은 그대로.
	// 시뮬 비교도 같은 덮어쓰기로 계산한다(CompareWithSim의 InstanceOverrides).
	Spec.InstanceOverrides.Add(TEXT("SpreadAngleMultiplier_Aiming"), 0.0);
	Spec.InstanceOverrides.Add(TEXT("SpreadAngleMultiplier_StandingStill"), 0.0);
}

FTunerPIEVerifyStatus GetLastRunStatus()
{
	using namespace DriverDetail;
	FTunerPIEVerifyStatus Status;
	Status.State = GLastRun.State;
	Status.Spec = GLastRun.Spec;
	Status.CsvPath = GLastRun.CsvPath;
	Status.bCompared = GLastRun.bCompared;
	Status.Compare = GLastRun.Compare;
	Status.VolleyCompares = GLastRun.VolleyCompares;
	Status.bWaitingForContinue = GLastRun.bWaitingForContinue;
	Status.VolleyImpacts = (GActiveRunner.IsValid() && GLastRun.State == ETunerPIERunState::Running)
		? SummarizeImpacts(GActiveRunner->Logger.GetLog()) : GLastRun.VolleyImpacts;
	Status.KillVolleys = GLastRun.KillVolleys;
	Status.RecoilCompares = GLastRun.RecoilCompares;
	Status.bBurstCompared = GLastRun.bBurstCompared;
	Status.BurstCompare = GLastRun.BurstCompare;
	for (FTunerPIERecoilReport& R : Status.RecoilCompares)
	{
		R.Trajectory.Reset(); // MCP 응답을 가볍게(전체는 _recoil_traj.csv)
	}
	if (GLastRun.KillVolleys.Num() > 0)
	{
		Status.KillMarkdown = FormatKillMarkdown(GLastRun.KillVolleys);
	}
	if (GLastRun.bCompared || (GLastRun.Spec.bKillCheck && GLastRun.State != ETunerPIERunState::Running))
	{
		Status.ReportPath = FPaths::ChangeExtension(GLastRun.CsvPath, TEXT("md"));
	}
	if (GActiveRunner.IsValid() && GLastRun.State == ETunerPIERunState::Running)
	{
		const FTunerPIESpreadLog& Log = GActiveRunner->Logger.GetLog();
		Status.Summary = Summarize(Log);
		Status.Message = Log.Notes.Num() > 0 ? FString::Printf(TEXT("진행 중: %s"), *Log.Notes.Last().Text) : FString(TEXT("진행 중: PIE 시작 대기"));
	}
	else
	{
		Status.Summary = GLastRun.Summary;
		Status.Message = GLastRun.Message;
	}

	// delay 확인 중이면 두 실행 사이에도 Running으로 보이게 한다.
	switch (GDelayCheck.State)
	{
	case ETunerPIERunState::Running:
		Status.State = ETunerPIERunState::Running;
		Status.Message = FString::Printf(TEXT("[delay 확인 %d/2] %s"), GDelayCheck.Stage, *Status.Message);
		break;
	case ETunerPIERunState::Failed:
		Status.State = ETunerPIERunState::Failed;
		Status.Message = FString::Printf(TEXT("delay 확인 실패: %s"), *GDelayCheck.Message);
		break;
	case ETunerPIERunState::Succeeded:
		Status.bDelayCheck = true;
		Status.DelayCheck = GDelayCheck.Report;
		Status.Message = GDelayCheck.Message;
		Status.ReportPath = GDelayCheck.ReportPath;
		break;
	default:
		break;
	}
	return Status;
}

TValueOrError<FTunerPIERunSpec, FString> MakeComparisonRunSpec(FName WeaponId, int32 ShotCount, bool bAim, FName DisplayStatId)
{
	TValueOrError<FTunerPIERunSpec, FString> Spec = MakeRunSpec(WeaponId, ShotCount, bAim);
	if (Spec.HasError())
	{
		return Spec;
	}
	FTunerPIERunSpec S = Spec.StealValue();
	if (!DisplayStatId.IsNone())
	{
		const TValueOrError<void, FString> Valid = DriverDetail::ValidateDisplayStat(DisplayStatId, WeaponId);
		if (Valid.HasError())
		{
			return MakeError(Valid.GetError());
		}
	}
	S.VolleyCount = 2;
	S.bHoldBetweenVolleys = true;
	S.bMarkImpacts = true;
	S.DisplayStatId = DisplayStatId;
	S.WindowSize = FIntPoint(1600, 900);
	// 반동 스탯 비교면 반동만 남기고 탄퍼짐을 끈다. 그 밖(탄퍼짐 비교)은 MakeRunSpec 기본(반동·점사 끔).
	const FTunerStatDesc* DisplayDesc = DisplayStatId.IsNone() ? nullptr : FTunerStatRegistry::Find(DisplayStatId);
	if (DisplayDesc && DisplayDesc->AccessorType == Recoil::GetAccessorType())
	{
		S.bDisableCombat = false;
		IsolateSpreadOff(S);
	}
	return MakeValue(MoveTemp(S));
}

TValueOrError<FTunerPIERunSpec, FString> MakeBurstRunSpec(FName WeaponId, int32 ShotCount, int32 SwapAfterShot)
{
	TValueOrError<FTunerPIERunSpec, FString> Spec = MakeRunSpec(WeaponId, ShotCount, /*bAim*/ true);
	if (Spec.HasError())
	{
		return Spec;
	}
	if (SwapAfterShot < 0 || SwapAfterShot >= ShotCount)
	{
		return MakeError(FString::Printf(TEXT("SwapAfterShot는 0(안 바꿈) ~ ShotCount-1 (%d)"), SwapAfterShot));
	}
	TValueOrError<FString, FString> ProfilePath = Recoil::FindProfileForWeapon(WeaponId);
	if (ProfilePath.HasError())
	{
		return MakeError(ProfilePath.StealError());
	}
	const UTunerCombatProfile* Profile = LoadObject<UTunerCombatProfile>(nullptr, *ProfilePath.GetValue());
	if (!Profile || !Profile->ToBurstParams().IsEnabled())
	{
		return MakeError(FString::Printf(TEXT("%s: 점사가 꺼져 있음(BurstCount 0, %s). 먼저 <Weapon>.BurstCount 변경안을 승인한다"),
			*WeaponId.ToString(), *ProfilePath.GetValue()));
	}
	FTunerPIERunSpec S = Spec.StealValue();
	S.bTapFire = true;
	S.SwapAfterShot = SwapAfterShot;
	// 점사 확인: 점사·반동은 켜고 탄퍼짐은 끈다.
	S.bDisableCombat = false;
	IsolateSpreadOff(S);
	return MakeValue(MoveTemp(S));
}

TValueOrError<FTunerPIERunSpec, FString> MakeKillCheckRunSpec(FName WeaponId, double DistanceMeters, bool bTwoVolleys)
{
	if (!(DistanceMeters >= 2.0 && DistanceMeters <= 9.0))
	{
		return MakeError(TEXT("DistanceMeters는 2~9(측정 맵 벽이 정면 약 10m)"));
	}
	if (Damage::GetDamageStatId(WeaponId).IsNone())
	{
		return MakeError(FString::Printf(TEXT("%s의 데미지 스탯이 없음"), *WeaponId.ToString()));
	}
	TValueOrError<FTunerPIERunSpec, FString> Spec = MakeRunSpec(WeaponId, DriverDetail::KillShotCap, /*bAim*/ true);
	if (Spec.HasError())
	{
		return Spec;
	}
	FTunerPIERunSpec S = Spec.StealValue();
	S.bKillCheck = true;
	S.TargetDistanceMeters = DistanceMeters;
	S.ObserveSecs = 1.0;
	// 처치 확인: 데미지만 측정한다. 반동·점사(MakeRunSpec 기본 끔)와 탄퍼짐을 꺼서 모든 발이 조준한 가슴에 맞게 한다.
	IsolateSpreadOff(S);
	if (bTwoVolleys)
	{
		S.VolleyCount = 2;
		S.bHoldBetweenVolleys = true;
		S.WindowSize = FIntPoint(1600, 900);
	}
	return MakeValue(MoveTemp(S));
}

TValueOrError<void, FString> ContinueSpreadRun()
{
	using namespace DriverDetail;
	if (!GActiveRunner.IsValid() || GActiveRunner->Step != EStep::Hold)
	{
		return MakeError(TEXT("연사 사이에서 대기 중인 PIE 실행이 없음"));
	}
	GActiveRunner->bContinueRequested = true;
	return MakeValue();
}

TValueOrError<void, FString> ValidateInstanceOverrides(const TMap<FString, double>& Overrides)
{
	FTunerSpreadParams Probe;
	for (const TPair<FString, double>& Pair : Overrides)
	{
		if (Spread::SetParam(Probe, Pair.Key, Pair.Value).HasError())
		{
			return MakeError(FString::Printf(TEXT("덮어쓰기는 시뮬레이터 입력 프로퍼티만 가능: %s"), *Pair.Key));
		}
		if (!(Pair.Value >= 0.0 && Pair.Value <= 100.0))
		{
			return MakeError(FString::Printf(TEXT("덮어쓰기 값은 0~100: %s = %f"), *Pair.Key, Pair.Value));
		}
	}
	return MakeValue();
}

TValueOrError<FString, FString> StartDelayCheck(FName WeaponId, int32 ShotCount, double DelaySecs)
{
	using namespace DriverDetail;

	if (GDelayCheck.State == ETunerPIERunState::Running)
	{
		return MakeError(TEXT("이미 delay 확인이 진행 중"));
	}
	if (!(DelaySecs >= 0.0 && DelaySecs <= 5.0))
	{
		return MakeError(TEXT("DelaySecs는 0~5"));
	}
	TValueOrError<FTunerPIERunSpec, FString> Base = MakeRunSpec(WeaponId, ShotCount, /*bAim*/ false);
	if (Base.HasError())
	{
		return MakeError(Base.StealError());
	}
	TValueOrError<FTunerSpreadParams, FString> Params = Spread::ReadSpreadParams(WeaponId);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}
	const double AssetDelay = Params.GetValue().SpreadRecoveryCooldownDelay;
	if (FMath::IsNearlyEqual(AssetDelay, DelaySecs, 1.0e-3))
	{
		return MakeError(FString::Printf(TEXT("DelaySecs %.3f가 에셋 값 %.3f와 같아 비교 의미 없음"), DelaySecs, AssetDelay));
	}

	FTunerPIERunSpec OverrideSpec = Base.GetValue();
	OverrideSpec.InstanceOverrides.Add(TEXT("SpreadRecoveryCooldownDelay"), DelaySecs);
	// 수정 가정에서는 회복이 delay만큼 늦으므로 관찰 시간을 늘린다(실측 곡선 비교 구간도 같이 길어짐).
	OverrideSpec.ObserveSecs = FMath::Min(10.0, OverrideSpec.ObserveSecs + DelaySecs);
	FTunerPIERunSpec BaseSpec = Base.GetValue();
	BaseSpec.ObserveSecs = OverrideSpec.ObserveSecs;

	const TValueOrError<FString, FString> Started = StartSpreadRunImpl(BaseSpec);
	if (Started.HasError())
	{
		return MakeError(Started.GetError());
	}
	GDelayCheck = FDelayCheck();
	GDelayCheck.State = ETunerPIERunState::Running;
	GDelayCheck.Stage = 1;
	GDelayCheck.DelaySecs = DelaySecs;
	GDelayCheck.OverrideSpec = OverrideSpec;
	GDelayCheck.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { return TickDelayCheck(); }));
	return MakeValue(FString::Printf(TEXT("delay 확인 시작: %s %d발 비조준, delay 에셋 %.3fs → PIE 인스턴스만 %.3fs. 실행 2회(각 수십 초). 기준 기록: %s"),
		*WeaponId.ToString(), ShotCount, AssetDelay, DelaySecs, *Started.GetValue()));
}

FTunerPIERunResult GetLastRun()
{
	using namespace DriverDetail;
	FTunerPIERunResult Result = GLastRun;
	if (GActiveRunner.IsValid() && Result.State == ETunerPIERunState::Running)
	{
		Result.Log = GActiveRunner->Logger.GetLog();
		Result.Summary = Summarize(Result.Log);
	}
	return Result;
}

TValueOrError<FString, FString> StartSpreadRun(const FTunerPIERunSpec& Spec)
{
	using namespace DriverDetail;

	if (GDelayCheck.State == ETunerPIERunState::Running)
	{
		return MakeError(TEXT("delay 확인이 진행 중"));
	}
	TValueOrError<FString, FString> Started = StartSpreadRunImpl(Spec);
	if (Started.HasValue())
	{
		// 일반 실행이 최신이 되므로 이전 delay 확인 결과는 상태에서 뺀다.
		GDelayCheck = FDelayCheck();
	}
	return Started;
}

TValueOrError<FString, FString> DriverDetail::StartSpreadRunImpl(const FTunerPIERunSpec& Spec)
{
	using namespace DriverDetail;

	if (!GEditor)
	{
		return MakeError(TEXT("GEditor 없음"));
	}
	if (GActiveRunner.IsValid() || GEditor->IsPlaySessionInProgress())
	{
		return MakeError(TEXT("이미 PIE 또는 PIE 실행이 진행 중"));
	}
	if (Spec.ShotCount < 1 || Spec.ShotCount > 60)
	{
		return MakeError(TEXT("ShotCount는 1~60"));
	}
	if (Spec.SwapAfterShot < 0 || (Spec.SwapAfterShot > 0 && Spec.SwapAfterShot >= Spec.ShotCount))
	{
		return MakeError(TEXT("SwapAfterShot는 0 또는 ShotCount보다 작게"));
	}
	if (Spec.FixedFps < 0.0 || (Spec.FixedFps > 0.0 && (Spec.FixedFps < 10.0 || Spec.FixedFps > 240.0)))
	{
		return MakeError(TEXT("FixedFps는 0(실시간) 또는 10~240"));
	}
	if (Spec.ObserveSecs < 0.0 || Spec.ObserveSecs > 10.0)
	{
		return MakeError(TEXT("ObserveSecs는 0~10"));
	}
	if (const TValueOrError<void, FString> Valid = ValidateInstanceOverrides(Spec.InstanceOverrides); Valid.HasError())
	{
		return MakeError(Valid.GetError());
	}
	if (Spec.VolleyCount < 1 || Spec.VolleyCount > 2)
	{
		return MakeError(TEXT("VolleyCount는 1~2"));
	}
	if (Spec.bKillCheck && !(Spec.TargetDistanceMeters >= 2.0 && Spec.TargetDistanceMeters <= 9.0))
	{
		return MakeError(TEXT("TargetDistanceMeters는 2~9"));
	}
	if (Spec.WindowSize.X < 0 || Spec.WindowSize.Y < 0 || Spec.WindowSize.X > 7680 || Spec.WindowSize.Y > 4320)
	{
		return MakeError(TEXT("WindowSize는 0(기본) 또는 7680×4320 이하"));
	}
	const FTunerStatDesc* DisplayDesc = nullptr;
	if (!Spec.DisplayStatId.IsNone())
	{
		DisplayDesc = FTunerStatRegistry::Find(Spec.DisplayStatId);
		// 같은 무기 검사는 아이템 정의에서 무기 Id를 안 뒤(아래). 여기서는 종류만.
		if (!DisplayDesc || (DisplayDesc->AccessorType != TEXT("PropertyPath") && DisplayDesc->AccessorType != Recoil::GetAccessorType()))
		{
			return MakeError(FString::Printf(TEXT("표시 스탯 %s는 없거나 프로퍼티 경로·반동 스탯이 아님"), *Spec.DisplayStatId.ToString()));
		}
	}
	const FString& MapPath = Spec.MapPath;
	const FString& ItemDefPath = Spec.ItemDefPath;

	TUniquePtr<FRunner> Runner = MakeUnique<FRunner>();
	Runner->Spec = Spec;
	Runner->DisplayDesc = DisplayDesc;
	Runner->AdsAction.Reset(LoadObject<UInputAction>(nullptr, AdsActionPath));
	Runner->FireAutoAction.Reset(LoadObject<UInputAction>(nullptr, FireAutoActionPath));
	Runner->FireAction.Reset(LoadObject<UInputAction>(nullptr, FireActionPath));
	if (!Runner->AdsAction || !Runner->FireAutoAction || !Runner->FireAction)
	{
		return MakeError(TEXT("입력 액션 에셋을 찾지 못함"));
	}
	if (!ItemDefPath.IsEmpty())
	{
		UClass* ItemClass = LoadObject<UClass>(nullptr, *ItemDefPath);
		if (!ItemClass)
		{
			return MakeError(FString::Printf(TEXT("아이템 정의 클래스를 찾지 못함: %s"), *ItemDefPath));
		}
		Runner->ItemDef.Reset(ItemClass);
		// ID_Rifle_C → "Rifle": 무기 인스턴스 클래스(B_WeaponInstance_Rifle_C) 이름 필터
		Runner->WeaponFilter = ItemClass->GetName();
		Runner->WeaponFilter.RemoveFromStart(TEXT("ID_"));
		Runner->WeaponFilter.RemoveFromEnd(TEXT("_C"));
	}
	if (DisplayDesc && DisplayDesc->AccessorType == Recoil::GetAccessorType())
	{
		const TValueOrError<void, FString> Valid = ValidateDisplayStat(Spec.DisplayStatId, Runner->WeaponFilter.IsEmpty() ? NAME_None : FName(*Runner->WeaponFilter));
		if (Valid.HasError())
		{
			return MakeError(Valid.GetError());
		}
	}

	// Lyra 에디터 엔진은 GlobalMapOverride가 아니라 에디터에 열린 맵의 ForceStandaloneNetMode를 보고
	// PIE를 Standalone으로 강제한다(LyraEditorEngine.cpp:55-70). 그래서 대상 맵을 에디터에서 먼저 연다.
	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
	if (!EditorWorld || EditorWorld->GetOutermost()->GetName() != MapPath)
	{
		if (EditorWorld && EditorWorld->GetOutermost()->IsDirty())
		{
			return MakeError(FString::Printf(TEXT("현재 맵 %s에 저장 안 된 변경이 있어 %s를 열지 않음"), *EditorWorld->GetOutermost()->GetName(), *MapPath));
		}
		EditorWorld = UEditorLoadingAndSavingUtils::LoadMap(MapPath);
		if (!EditorWorld)
		{
			return MakeError(FString::Printf(TEXT("맵을 열지 못함: %s"), *MapPath));
		}
	}
	if (const AWorldSettings* WorldSettings = EditorWorld->GetWorldSettings())
	{
		const FBoolProperty* ForceProp = FindFProperty<FBoolProperty>(WorldSettings->GetClass(), TEXT("ForceStandaloneNetMode"));
		if (ForceProp && ForceProp->GetPropertyValue_InContainer(WorldSettings))
		{
			return MakeError(FString::Printf(TEXT("%s는 ForceStandaloneNetMode라 Play As Client 불가"), *MapPath));
		}
	}

	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LyraTuner/PIE"));
	Runner->CsvPath = Dir / FString::Printf(TEXT("run_%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	Runner->WallStart = FPlatformTime::Seconds();

	// 프로젝트 PIE 설정을 바꾸지 않도록 임시 설정 오브젝트를 쓴다.
	ULevelEditorPlaySettings* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage());
	Settings->SetPlayNetMode(EPlayNetMode::PIE_Client);
	Settings->SetPlayNumberOfClients(1);
	Settings->SetRunUnderOneProcess(true);
	if (Spec.WindowSize.X > 0 && Spec.WindowSize.Y > 0)
	{
		Settings->NewWindowWidth = Spec.WindowSize.X;
		Settings->NewWindowHeight = Spec.WindowSize.Y;
		// 녹화 화면 고정: 가운데가 아니라 왼쪽 위 고정 위치(화면 픽셀). 오른쪽은 녹화 콘솔 자리.
		Settings->CenterNewWindow = false;
		Settings->NewWindowPosition = FIntPoint(40, 200);
	}
	Runner->PlaySettings.Reset(Settings);

	FRunner* Raw = Runner.Get();
	Runner->PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(Raw, &FRunner::OnWorldPostActorTick);
	Runner->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		if (GActiveRunner.IsValid() && GActiveRunner->TickWall())
		{
			return true;
		}
		GActiveRunner.Reset();
		return false;
	}));
	Runner->AddInfo(FString::Printf(TEXT("map %s item %s shots %d aim %d fixed fps %.1f observe %.2fs overrides %d"),
		*MapPath, *ItemDefPath, Spec.ShotCount, Spec.bAim ? 1 : 0, Spec.FixedFps, Spec.ObserveSecs, Spec.InstanceOverrides.Num()));
	Runner->ApplyFixedStep();
	Runner->ApplyNoBackgroundThrottle();
	Runner->RunWallStart = FPlatformTime::Seconds();
	Runner->RunFrameStart = GFrameCounter;
	Runner->ApplyNoBots(Spec.bKillCheck ? 1 : 0);
	if (Spec.bKillCheck)
	{
		Runner->DamageStatId = Damage::GetDamageStatId(FName(*Runner->WeaponFilter));
	}
	if (Spec.bMarkImpacts)
	{
		Runner->ApplyHitCVars();
	}
	if (Spec.bDisableCombat)
	{
		Runner->ApplyCombatCVar();
	}
	Runner->AddInfo(FString::Printf(TEXT("isolation: combat %s, spread %s"), Spec.bDisableCombat ? TEXT("off") : TEXT("on"),
		Spec.InstanceOverrides.Contains(TEXT("SpreadAngleMultiplier_Aiming")) && Spec.InstanceOverrides[TEXT("SpreadAngleMultiplier_Aiming")] == 0.0 ? TEXT("off") : TEXT("on")));
	if (Spec.WindowSize.X > 0 && Spec.WindowSize.Y > 0)
	{
		Runner->ApplyQuietScreen();
	}
	GActiveRunner = MoveTemp(Runner);

	GLastRun = FTunerPIERunResult();
	GLastRun.State = ETunerPIERunState::Running;
	GLastRun.Spec = Spec;
	GLastRun.CsvPath = GActiveRunner->CsvPath;

	FRequestPlaySessionParams Params;
	Params.WorldType = EPlaySessionWorldType::PlayInEditor;
	Params.EditorPlaySettings = Settings;
	Params.GlobalMapOverride = MapPath;
	GEditor->RequestPlaySession(Params);

	return MakeValue(GActiveRunner->CsvPath);
}
}

#include "TunerSpreadSim.h"

#include "Curves/CurveFloat.h"
#include "TunerReflection.h"
#include "UObject/UnrealType.h"

namespace
{
	/** 시뮬레이터가 읽는 무기 에셋 경로. LyraGame에 링크하지 않으므로 클래스 대신 경로로 찾는다. */
	struct FWeaponSimSource
	{
		FName WeaponId;
		/** 기반 무기 Id. Lyra 무기는 자기 자신, 생성 무기는 복제 원본(v0.6). */
		FName BaseWeapon;
		/** ULyraRangedWeaponInstance를 상속한 BP 생성 클래스. */
		FString InstanceClassPath;
		/** GA_Weapon_Fire를 상속한 발사 어빌리티 BP 생성 클래스. */
		FString FireAbilityClassPath;
		/** 아이템 정의 BP 생성 클래스(PIE 지급용, 내부 조사 노트 "Lyra 무기 데이터"). */
		FString ItemDefClassPath;
	};

	/** Lyra 무기(하드코딩). */
	const TArray<FWeaponSimSource>& BaseWeaponSources()
	{
		static const TArray<FWeaponSimSource> Sources =
		{
			{
				TEXT("Rifle"), TEXT("Rifle"),
				TEXT("/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C"),
				TEXT("/ShooterCore/Weapons/Rifle/GA_Weapon_Fire_Rifle_Auto.GA_Weapon_Fire_Rifle_Auto_C"),
				TEXT("/ShooterCore/Weapons/Rifle/ID_Rifle.ID_Rifle_C"),
			},
			{
				TEXT("Pistol"), TEXT("Pistol"),
				TEXT("/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol.B_WeaponInstance_Pistol_C"),
				TEXT("/ShooterCore/Weapons/Pistol/GA_Weapon_Fire_Pistol.GA_Weapon_Fire_Pistol_C"),
				TEXT("/ShooterCore/Weapons/Pistol/ID_Pistol.ID_Pistol_C"),
			},
		};
		return Sources;
	}

	/** 생성 무기(v0.6 S5). 에디터 시작·Create 때 등록, 정리 때 해제. */
	TArray<FWeaponSimSource>& GeneratedWeaponSources()
	{
		static TArray<FWeaponSimSource> Sources;
		return Sources;
	}

	/** 기반 + 생성 순서. 등록·해제 때 바뀌므로 포인터를 그 너머로 들고 있지 않는다. */
	const FWeaponSimSource* FindSource(FName WeaponId)
	{
		const auto ById = [WeaponId](const FWeaponSimSource& S) { return S.WeaponId == WeaponId; };
		if (const FWeaponSimSource* Base = BaseWeaponSources().FindByPredicate(ById))
		{
			return Base;
		}
		return GeneratedWeaponSources().FindByPredicate(ById);
	}

	template <typename FunctorType>
	void ForEachSource(FunctorType&& Fn)
	{
		for (const FWeaponSimSource& Source : BaseWeaponSources())
		{
			Fn(Source);
		}
		for (const FWeaponSimSource& Source : GeneratedWeaponSources())
		{
			Fn(Source);
		}
	}

	using LyraTuner::Reflection::ReadCurve;
	using LyraTuner::Reflection::ReadNumber;

	TValueOrError<bool, FString> ReadBool(const UObject* Owner, const TCHAR* Name)
	{
		const FBoolProperty* Prop = FindFProperty<FBoolProperty>(Owner->GetClass(), Name);
		if (!Prop)
		{
			return MakeError(FString::Printf(TEXT("Bool property '%s' not found on %s"), Name, *Owner->GetClass()->GetName()));
		}
		return MakeValue(Prop->GetPropertyValue_InContainer(Owner));
	}

	/** 자세를 충분히 유지한 정상 상태 배율. Lyra UpdateMultipliers의 목표값과 같다. */
	struct FSteadyMultiplier
	{
		float Combined = 1.0f;
		/** Lyra UpdateMultipliers의 반환값(bMinMultipliers). */
		bool bAtMin = false;
	};

	FSteadyMultiplier ComputeSteadyMultiplier(const FTunerSpreadParams& P, const FTunerFireScenario& S)
	{
		// LyraRangedWeaponInstance.cpp UpdateMultipliers(166-216)의 판정을 정상 상태 값으로 옮긴 것.
		const float StandingStillTarget = static_cast<float>(P.Multiplier_StandingStill);
		const float Standing = S.bStandingStill ? StandingStillTarget : 1.0f;
		const bool bStandingAtMin = FMath::IsNearlyEqual(Standing, StandingStillTarget, StandingStillTarget * 0.1f);

		const float Crouching = S.bCrouching ? static_cast<float>(P.Multiplier_Crouching) : 1.0f;

		const float JumpFall = S.bJumpingOrFalling ? static_cast<float>(P.Multiplier_JumpingOrFalling) : 1.0f;
		const bool bJumpFallIs1 = FMath::IsNearlyEqual(JumpFall, 1.0f, 0.05f);

		const float AimingTarget = static_cast<float>(P.Multiplier_Aiming);
		const float Aiming = S.bAiming ? AimingTarget : 1.0f;
		const bool bAimingAtTarget = FMath::IsNearlyEqual(Aiming, AimingTarget, KINDA_SMALL_NUMBER);

		FSteadyMultiplier Result;
		Result.Combined = Aiming * Standing * Crouching * JumpFall;
		// 앉기 배율은 정상 상태에서 항상 목표값이므로 판정에서 참.
		Result.bAtMin = bStandingAtMin && bJumpFallIs1 && bAimingAtTarget;
		return Result;
	}
}

void FTunerSpreadParams::RecomputeRanges()
{
	// Lyra ComputeHeatRange: 세 커브 time 범위의 합집합(빈 커브는 0~0).
	float Min1, Max1, Min2, Max2, Min3, Max3;
	HeatToHeatPerShot.GetTimeRange(Min1, Max1);
	HeatToCoolDownPerSecond.GetTimeRange(Min2, Max2);
	HeatToSpread.GetTimeRange(Min3, Max3);
	MinHeat = FMath::Min3(Min1, Min2, Min3);
	MaxHeat = FMath::Max3(Max1, Max2, Max3);

	// Lyra ComputeSpreadRange: HeatToSpread 값 범위의 최소.
	float MinValue, MaxValue;
	HeatToSpread.GetValueRange(MinValue, MaxValue);
	MinSpread = MinValue;
}

namespace
{
	/** 무기 인스턴스 프로퍼티 이름 → 입력값 필드. 커브 키는 작업 7에서 추가. */
	double* FindParamField(FTunerSpreadParams& P, const FString& PropertyPath)
	{
		if (PropertyPath == TEXT("SpreadAngleMultiplier_Aiming")) { return &P.Multiplier_Aiming; }
		if (PropertyPath == TEXT("SpreadAngleMultiplier_StandingStill")) { return &P.Multiplier_StandingStill; }
		if (PropertyPath == TEXT("SpreadAngleMultiplier_Crouching")) { return &P.Multiplier_Crouching; }
		if (PropertyPath == TEXT("SpreadAngleMultiplier_JumpingOrFalling")) { return &P.Multiplier_JumpingOrFalling; }
		if (PropertyPath == TEXT("SpreadRecoveryCooldownDelay")) { return &P.SpreadRecoveryCooldownDelay; }
		return nullptr;
	}

	/** 상수 커브 0번 키 경로(StatDesc.PropertyPath)에 해당하는 시뮬 입력 커브. */
	FRichCurve* FindParamCurve(FTunerSpreadParams& P, const FString& PropertyPath)
	{
		if (PropertyPath == TEXT("HeatToCoolDownPerSecondCurve.EditorCurveData.Keys[0].Value")) { return &P.HeatToCoolDownPerSecond; }
		if (PropertyPath == TEXT("HeatToHeatPerShotCurve.EditorCurveData.Keys[0].Value")) { return &P.HeatToHeatPerShot; }
		if (PropertyPath == TEXT("HeatToSpreadCurve.EditorCurveData.Keys[0].Value")) { return &P.HeatToSpread; }
		return nullptr;
	}

	/** 키가 정확히 1개인 커브만 다룬다. 여러 키 중 하나만 바꾸면 커브 모양이 바뀌기 때문. */
	TValueOrError<FRichCurve*, FString> FindConstantCurve(FTunerSpreadParams& P, const FString& PropertyPath)
	{
		FRichCurve* Curve = FindParamCurve(P, PropertyPath);
		if (!Curve)
		{
			return MakeError(FString::Printf(TEXT("Spread sim does not model property '%s'"), *PropertyPath));
		}
		if (Curve->GetNumKeys() != 1)
		{
			return MakeError(FString::Printf(TEXT("'%s' has %d keys; only single-key (constant) curves are supported"),
				*PropertyPath, Curve->GetNumKeys()));
		}
		return MakeValue(Curve);
	}
}

FName LyraTuner::Spread::FindWeaponForObjectPath(const FString& ObjectPath)
{
	FName Found = NAME_None;
	ForEachSource([&](const FWeaponSimSource& Source)
	{
		if (Found.IsNone() && ObjectPath == Source.InstanceClassPath)
		{
			Found = Source.WeaponId;
		}
	});
	return Found;
}

FString LyraTuner::Spread::GetInstanceClassPath(FName WeaponId)
{
	const FWeaponSimSource* Source = FindSource(WeaponId);
	return Source ? Source->InstanceClassPath : FString();
}

FString LyraTuner::Spread::GetItemDefClassPath(FName WeaponId)
{
	const FWeaponSimSource* Source = FindSource(WeaponId);
	return Source ? Source->ItemDefClassPath : FString();
}

FName LyraTuner::Spread::GetBaseWeapon(FName WeaponId)
{
	const FWeaponSimSource* Source = FindSource(WeaponId);
	return Source ? Source->BaseWeapon : NAME_None;
}

bool LyraTuner::Spread::IsGeneratedWeapon(FName WeaponId)
{
	return GeneratedWeaponSources().ContainsByPredicate([WeaponId](const FWeaponSimSource& S) { return S.WeaponId == WeaponId; });
}

TValueOrError<void, FString> LyraTuner::Spread::RegisterGeneratedWeapon(FName WeaponId, FName BaseWeapon, const FString& InstanceClassPath,
	const FString& FireAbilityClassPath, const FString& ItemDefClassPath)
{
	if (WeaponId.IsNone() || InstanceClassPath.IsEmpty() || FireAbilityClassPath.IsEmpty() || ItemDefClassPath.IsEmpty())
	{
		return MakeError(TEXT("생성 무기 등록: Id·경로가 비어 있음"));
	}
	if (BaseWeaponSources().ContainsByPredicate([WeaponId](const FWeaponSimSource& S) { return S.WeaponId == WeaponId; }))
	{
		return MakeError(FString::Printf(TEXT("생성 무기 등록: %s는 기반 무기 Id"), *WeaponId.ToString()));
	}
	if (!BaseWeaponSources().ContainsByPredicate([BaseWeapon](const FWeaponSimSource& S) { return S.WeaponId == BaseWeapon; }))
	{
		return MakeError(FString::Printf(TEXT("생성 무기 등록: 기반 무기 %s 없음"), *BaseWeapon.ToString()));
	}
	UnregisterGeneratedWeapon(WeaponId);
	GeneratedWeaponSources().Add({ WeaponId, BaseWeapon, InstanceClassPath, FireAbilityClassPath, ItemDefClassPath });
	return MakeValue();
}

bool LyraTuner::Spread::UnregisterGeneratedWeapon(FName WeaponId)
{
	return GeneratedWeaponSources().RemoveAll([WeaponId](const FWeaponSimSource& S) { return S.WeaponId == WeaponId; }) > 0;
}

TValueOrError<double, FString> LyraTuner::Spread::GetParam(const FTunerSpreadParams& Params, const FString& PropertyPath)
{
	FTunerSpreadParams& Mutable = const_cast<FTunerSpreadParams&>(Params);
	if (const double* Field = FindParamField(Mutable, PropertyPath))
	{
		return MakeValue(*Field);
	}
	TValueOrError<FRichCurve*, FString> Curve = FindConstantCurve(Mutable, PropertyPath);
	if (Curve.HasError())
	{
		return MakeError(Curve.StealError());
	}
	return MakeValue(static_cast<double>(Curve.GetValue()->GetFirstKey().Value));
}

TValueOrError<void, FString> LyraTuner::Spread::SetParam(FTunerSpreadParams& Params, const FString& PropertyPath, double Value)
{
	if (double* Field = FindParamField(Params, PropertyPath))
	{
		*Field = Value;
		return MakeValue();
	}
	TValueOrError<FRichCurve*, FString> Curve = FindConstantCurve(Params, PropertyPath);
	if (Curve.HasError())
	{
		return MakeError(Curve.StealError());
	}
	// 에셋과 같은 float 정밀도로 저장한다. 키 시간은 그대로라 heat 범위는 바뀌지 않지만 일관성을 위해 다시 계산한다.
	FRichCurve& C = *Curve.GetValue();
	C.UpdateOrAddKey(C.GetFirstKey().Time, static_cast<float>(Value));
	Params.RecomputeRanges();
	return MakeValue();
}

TArray<FName> LyraTuner::Spread::GetSupportedWeapons()
{
	TArray<FName> Result;
	ForEachSource([&Result](const FWeaponSimSource& Source) { Result.Add(Source.WeaponId); });
	return Result;
}

TValueOrError<FTunerSpreadParams, FString> LyraTuner::Spread::ReadSpreadParams(FName WeaponId)
{
	const FWeaponSimSource* Source = FindSource(WeaponId);
	if (!Source)
	{
		return MakeError(FString::Printf(TEXT("Unsupported weapon for spread sim: %s"), *WeaponId.ToString()));
	}

	TValueOrError<UObject*, FString> Instance = LyraTuner::Reflection::LoadTargetObject(Source->InstanceClassPath);
	if (Instance.HasError())
	{
		return MakeError(Instance.StealError());
	}
	TValueOrError<UObject*, FString> Ability = LyraTuner::Reflection::LoadTargetObject(Source->FireAbilityClassPath);
	if (Ability.HasError())
	{
		return MakeError(Ability.StealError());
	}
	const UObject* Inst = Instance.GetValue();
	const UObject* Abil = Ability.GetValue();

	FTunerSpreadParams P;
	P.WeaponId = WeaponId;

	// 실패하면 바로 오류를 돌려주는 짧은 도우미.
#define LYRATUNER_TRY(Expr) { auto R = (Expr); if (R.HasError()) { return MakeError(R.StealError()); } }
#define LYRATUNER_TRY_ASSIGN(Target, Expr) { auto R = (Expr); if (R.HasError()) { return MakeError(R.StealError()); } Target = R.GetValue(); }

	LYRATUNER_TRY(ReadCurve(Inst, TEXT("HeatToSpreadCurve"), P.HeatToSpread));
	LYRATUNER_TRY(ReadCurve(Inst, TEXT("HeatToHeatPerShotCurve"), P.HeatToHeatPerShot));
	LYRATUNER_TRY(ReadCurve(Inst, TEXT("HeatToCoolDownPerSecondCurve"), P.HeatToCoolDownPerSecond));
	LYRATUNER_TRY_ASSIGN(P.SpreadRecoveryCooldownDelay, ReadNumber(Inst, TEXT("SpreadRecoveryCooldownDelay")));
	LYRATUNER_TRY_ASSIGN(P.bAllowFirstShotAccuracy, ReadBool(Inst, TEXT("bAllowFirstShotAccuracy")));
	LYRATUNER_TRY_ASSIGN(P.Multiplier_Aiming, ReadNumber(Inst, TEXT("SpreadAngleMultiplier_Aiming")));
	LYRATUNER_TRY_ASSIGN(P.Multiplier_StandingStill, ReadNumber(Inst, TEXT("SpreadAngleMultiplier_StandingStill")));
	LYRATUNER_TRY_ASSIGN(P.Multiplier_Crouching, ReadNumber(Inst, TEXT("SpreadAngleMultiplier_Crouching")));
	LYRATUNER_TRY_ASSIGN(P.Multiplier_JumpingOrFalling, ReadNumber(Inst, TEXT("SpreadAngleMultiplier_JumpingOrFalling")));
	LYRATUNER_TRY_ASSIGN(P.FireDelayTimeSecs, ReadNumber(Abil, TEXT("FireDelayTimeSecs")));

#undef LYRATUNER_TRY
#undef LYRATUNER_TRY_ASSIGN

	P.RecomputeRanges();
	return MakeValue(MoveTemp(P));
}

FTunerSpreadSimResult LyraTuner::Spread::Simulate(const FTunerSpreadParams& P, const FTunerFireScenario& S)
{
	FTunerSpreadSimResult Result;

	const float Dt = S.TickDeltaSecs > 0.0 ? static_cast<float>(S.TickDeltaSecs) : 1.0f / 60.0f;
	double Interval = S.FireIntervalSecs > 0.0 ? S.FireIntervalSecs : P.FireDelayTimeSecs;
	if (Interval <= 0.0)
	{
		Interval = Dt;
	}
	Result.FireIntervalSecs = Interval;
	// 발사는 틱 경계에서만 일어나므로 간격 이상인 첫 틱 수로 올림한다(아래 루프의 TimeEpsilon과 같은 기준).
	constexpr double TimeEpsilon = 1.0e-6;
	// 재활성화 프레임: 타이머 만료 프레임에 어빌리티가 끝나고 다음 프레임에 다시 활성화된다(PIE 실측).
	const int64 TicksPerShot = FMath::Max<int64>(1, FMath::CeilToInt64((Interval - TimeEpsilon) / Dt)) + (S.bReactivationFrame ? 1 : 0);
	Result.EffectiveFireIntervalSecs = TicksPerShot * static_cast<double>(Dt);
	const bool bReplay = S.ShotTimesSecs.Num() > 0;

	Result.Assumptions.Add(TEXT("배율은 자세를 충분히 유지한 정상 상태 값(FInterpTo·조준 블렌드 보간 미반영)"));
	Result.Assumptions.Add(S.bTickBeforeFire
		? TEXT("같은 프레임에서 무기 Tick(회복·첫 발 판정)이 발사보다 먼저")
		: TEXT("같은 프레임에서 발사가 무기 Tick보다 먼저(PIE 확인)"));
	if (bReplay)
	{
		Result.Assumptions.Add(FString::Printf(TEXT("사격 시각: 실측 %d발 재생, 틱 %.4fs"), S.ShotTimesSecs.Num(), static_cast<double>(Dt)));
	}
	else
	{
		Result.Assumptions.Add(FString::Printf(TEXT("발사 간격 %.3fs(%s) → 틱(%.4fs) 경계 올림%s → 실효 간격 %.4fs"),
			Interval,
			S.FireIntervalSecs > 0.0 ? TEXT("입력값") : TEXT("FireDelayTimeSecs"),
			static_cast<double>(Dt),
			S.bReactivationFrame ? TEXT(" + 재활성화 1틱(PIE 확인)") : TEXT(""),
			Result.EffectiveFireIntervalSecs));
	}
	Result.Assumptions.Add(S.RecoveryMode == ETunerSpreadRecoveryMode::LyraActual
		? TEXT("회복: 실제 Lyra 동작(LastFireTime 미갱신 → 월드 시간 > delay이면 매 틱)")
		: TEXT("회복: 비교용 수정 모드(마지막 발 이후 delay 경과 후)"));

	const FSteadyMultiplier Mult = ComputeSteadyMultiplier(P, S);
	const float MinHeat = static_cast<float>(P.MinHeat);
	const float MaxHeat = static_cast<float>(P.MaxHeat);
	const float MinSpread = static_cast<float>(P.MinSpread);
	const float Delay = static_cast<float>(P.SpreadRecoveryCooldownDelay);

	// Lyra는 float로 계산하므로 같은 정밀도를 쓴다.
	float Heat = (S.StartHeat == ETunerSpreadStartHeat::Equip) ? (MinHeat + MaxHeat) * 0.5f : MinHeat;
	float Spread = P.HeatToSpread.Eval(Heat);
	bool bFirstShotAccuracy = P.bAllowFirstShotAccuracy && Mult.bAtMin && FMath::IsNearlyEqual(Spread, MinSpread, KINDA_SMALL_NUMBER);

	// 수정 모드의 마지막 발 시각(월드 시간). 아직 안 쐈으면 아주 먼 과거.
	double LastFireWorldTime = -1.0e9;

	// LyraRangedWeaponInstance::Tick → UpdateSpread(140-164) + 첫 발 정확도 판정(81).
	auto TickWeapon = [&](double WorldTime)
	{
		const double TimeSinceFired = (S.RecoveryMode == ETunerSpreadRecoveryMode::LyraActual)
			? WorldTime                         // TimeSince(LastFireTime = 0)
			: WorldTime - LastFireWorldTime;
		if (TimeSinceFired > Delay)
		{
			const float CooldownRate = P.HeatToCoolDownPerSecond.Eval(Heat);
			Heat = FMath::Clamp(Heat - CooldownRate * Dt, MinHeat, MaxHeat);
			Spread = P.HeatToSpread.Eval(Heat);
		}
		const bool bMinSpread = FMath::IsNearlyEqual(Spread, MinSpread, KINDA_SMALL_NUMBER);
		bFirstShotAccuracy = P.bAllowFirstShotAccuracy && Mult.bAtMin && bMinSpread;
	};

	// 트레이스(현재 각도로 발사) 후 AddSpread. LyraGameplayAbility_RangedWeapon.cpp 391-393, 531-536.
	auto FireShot = [&](double RelTime, double WorldTime)
	{
		FTunerShotSample& Shot = Result.Shots.AddDefaulted_GetRef();
		Shot.ShotIndex = Result.Shots.Num();
		Shot.TimeSecs = RelTime;
		Shot.Heat = Heat;
		Shot.BaseSpreadAngle = Spread;
		Shot.bFirstShotAccuracy = bFirstShotAccuracy;
		Shot.Multiplier = bFirstShotAccuracy ? 0.0 : Mult.Combined;
		Shot.FinalSpreadAngle = Shot.BaseSpreadAngle * Shot.Multiplier;

		const float HeatPerShot = P.HeatToHeatPerShot.Eval(Heat);
		Heat = FMath::Clamp(Heat + HeatPerShot, MinHeat, MaxHeat);
		Spread = P.HeatToSpread.Eval(Heat);
		LastFireWorldTime = WorldTime;
	};

	// 재생 모드: 첫 발을 0으로 맞춘 실측 시각.
	TArray<double> ReplayTimes;
	for (const double T : S.ShotTimesSecs)
	{
		ReplayTimes.Add(T - S.ShotTimesSecs[0]);
	}

	const int32 ShotCount = bReplay ? ReplayTimes.Num() : FMath::Max(0, S.ShotCount);
	const double PostFire = FMath::Max(0.0, S.PostFireSimSecs);
	const double LastShotGuess = bReplay ? ReplayTimes.Last() : (ShotCount > 0 ? (ShotCount - 1) * Result.EffectiveFireIntervalSecs : 0.0);
	const double EndTimeGuess = LastShotGuess + PostFire + 1.0;
	const int64 MaxFrames = FMath::Min<int64>(FMath::CeilToInt64(EndTimeGuess / Dt) + 10, 10'000'000);

	int64 NextFireFrame = 0;
	double LastShotTime = -1.0;

	for (int64 Frame = 0; Frame < MaxFrames; ++Frame)
	{
		const double RelTime = Frame * static_cast<double>(Dt);
		const double WorldTime = S.StartWorldTimeSecs + RelTime;
		const int32 NextShot = Result.Shots.Num();
		const bool bFireThisFrame = NextShot < ShotCount
			&& (bReplay ? RelTime + TimeEpsilon >= ReplayTimes[NextShot] : Frame >= NextFireFrame);

		if (S.bTickBeforeFire)
		{
			TickWeapon(WorldTime);
		}
		if (bFireThisFrame)
		{
			FireShot(RelTime, WorldTime);
			NextFireFrame = Frame + TicksPerShot;
			LastShotTime = RelTime;
		}
		if (!S.bTickBeforeFire)
		{
			TickWeapon(WorldTime);
		}

		// 마지막 발 이후 회복 확인.
		if (ShotCount > 0 && Result.Shots.Num() == ShotCount)
		{
			if (Result.RecoveryTimeSecs < 0.0 && RelTime > LastShotTime
				&& FMath::IsNearlyEqual(Spread, MinSpread, KINDA_SMALL_NUMBER))
			{
				Result.RecoveryTimeSecs = RelTime - LastShotTime;
			}
			if (RelTime - LastShotTime >= PostFire)
			{
				break;
			}
		}
		else if (ShotCount == 0)
		{
			break;
		}
	}

	return Result;
}

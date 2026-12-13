#include "TunerRecoilModel.h"

#include "Math/RandomStream.h"
#include "Templates/TypeHash.h"

namespace TunerRecoilModelPrivate
{
	bool CheckRange(const TCHAR* Name, float Value, float Max, FString& OutError)
	{
		if (!FMath::IsFinite(Value) || Value < 0.0f || Value > Max)
		{
			OutError = FString::Printf(TEXT("%s = %g 은(는) 0 ~ %g 범위 밖"), Name, Value, Max);
			return false;
		}
		return true;
	}
}

FVector2D FTunerRecoilModel::ComputeKick(const FTunerRecoilParams& Params, int32 ShotIndex)
{
	const int32 Index = FMath::Max(ShotIndex, 0);
	// 시드와 발 번호를 섞어 발마다 독립된 스트림을 만든다(앞 발을 몇 번 뽑았는지와 상관없음)
	const FRandomStream Stream(static_cast<int32>(HashCombine(static_cast<uint32>(Params.PatternSeed), static_cast<uint32>(Index))));
	const double Scale = (Index == 0) ? Params.FirstShotScale : 1.0;
	const double Pitch = Params.VerticalKickDeg * Scale;
	const double Yaw = Params.HorizontalKickDeg * Scale * Stream.FRandRange(-1.0, 1.0);
	return FVector2D(Pitch, Yaw);
}

FVector2D FTunerRecoilModel::ApplyShot(const FTunerRecoilParams& Params, FTunerRecoilState& State, double Now)
{
	const FVector2D Kick = ComputeKick(Params, State.ShotIndex);
	State.AccumPitch += Kick.X;
	State.AccumYaw += Kick.Y;
	++State.ShotIndex;
	State.LastShotTime = Now;
	return Kick;
}

FVector2D FTunerRecoilModel::Recover(const FTunerRecoilParams& Params, FTunerRecoilState& State, double Now, double DeltaTime)
{
	if (State.LastShotTime < 0.0 || DeltaTime <= 0.0)
	{
		return FVector2D::ZeroVector;
	}
	const double RecoverStart = State.LastShotTime + Params.RecoveryDelay;
	const double Elapsed = Now - FMath::Max(RecoverStart, Now - DeltaTime);
	if (Elapsed <= 0.0)
	{
		return FVector2D::ZeroVector;
	}

	const FVector2D Accum(State.AccumPitch, State.AccumYaw);
	const double Length = Accum.Size();
	const double Budget = Params.RecoveryRateDegPerSec * Elapsed;
	FVector2D Delta = FVector2D::ZeroVector;
	if (Length <= Budget || Length <= UE_KINDA_SMALL_NUMBER)
	{
		// 남은 누적을 모두 되돌림 -> 다음 발은 다시 첫 발
		Delta = -Accum;
		State.AccumPitch = 0.0;
		State.AccumYaw = 0.0;
		State.ShotIndex = 0;
	}
	else
	{
		Delta = -Accum * (Budget / Length);
		State.AccumPitch += Delta.X;
		State.AccumYaw += Delta.Y;
	}
	return Delta;
}

bool FTunerRecoilModel::Validate(const FTunerRecoilParams& Params, FString& OutError)
{
	using namespace TunerRecoilModelPrivate;
	return CheckRange(TEXT("VerticalKickDeg"), Params.VerticalKickDeg, TunerCombatLimits::MaxKickDeg, OutError)
		&& CheckRange(TEXT("HorizontalKickDeg"), Params.HorizontalKickDeg, TunerCombatLimits::MaxKickDeg, OutError)
		&& CheckRange(TEXT("FirstShotScale"), Params.FirstShotScale, TunerCombatLimits::MaxFirstShotScale, OutError)
		&& CheckRange(TEXT("RecoveryDelay"), Params.RecoveryDelay, TunerCombatLimits::MaxRecoveryDelay, OutError)
		&& CheckRange(TEXT("RecoveryRateDegPerSec"), Params.RecoveryRateDegPerSec, TunerCombatLimits::MaxRecoveryRate, OutError);
}

bool FTunerRecoilModel::ValidateBurst(int32 BurstCount, float BurstCooldown, FString& OutError)
{
	if (BurstCount < 0 || BurstCount > TunerCombatLimits::MaxBurstCount)
	{
		OutError = FString::Printf(TEXT("BurstCount = %d 은(는) 0 ~ %d 범위 밖"), BurstCount, TunerCombatLimits::MaxBurstCount);
		return false;
	}
	return TunerRecoilModelPrivate::CheckRange(TEXT("BurstCooldown"), BurstCooldown, TunerCombatLimits::MaxBurstCooldown, OutError);
}

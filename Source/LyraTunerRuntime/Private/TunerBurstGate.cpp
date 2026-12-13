#include "TunerBurstGate.h"

ETunerBurstAction FTunerBurstGate::OnCommit(const FTunerBurstParams& Params, double Now)
{
	if (!Params.IsEnabled())
	{
		// 점사가 꺼졌으면(값 변경) 진행 중 점사를 정리한다
		return IsActive() || bBlocked ? Reset() : ETunerBurstAction::None;
	}
	if (Phase != ETunerBurstPhase::Firing)
	{
		// 새 점사(Cooldown 중 커밋은 차단이 안 걸린 경로라 새 점사로 본다)
		Phase = ETunerBurstPhase::Firing;
		ShotsInBurst = 0;
	}
	++ShotsInBurst;
	LastShotTime = Now;
	if (ShotsInBurst >= Params.BurstCount)
	{
		Phase = ETunerBurstPhase::Cooldown;
		bSawRelease = false;
		if (!bBlocked)
		{
			bBlocked = true;
			return ETunerBurstAction::Block;
		}
	}
	return ETunerBurstAction::None;
}

ETunerBurstAction FTunerBurstGate::OnAbilityEnded(const FTunerBurstParams& Params) const
{
	if (Params.IsEnabled() && Phase == ETunerBurstPhase::Firing && ShotsInBurst < Params.BurstCount)
	{
		return ETunerBurstAction::Reactivate;
	}
	return ETunerBurstAction::None;
}

ETunerBurstAction FTunerBurstGate::OnTick(const FTunerBurstParams& Params, double Now, bool bInputPressed)
{
	if (Phase != ETunerBurstPhase::Cooldown)
	{
		return ETunerBurstAction::None;
	}
	if (!bInputPressed)
	{
		bSawRelease = true;
	}
	const double Cooldown = Params.IsEnabled() ? Params.BurstCooldown : 0.0;
	if (bSawRelease && Now + TimeEpsilon >= LastShotTime + Cooldown)
	{
		Phase = ETunerBurstPhase::Idle;
		ShotsInBurst = 0;
		if (bBlocked)
		{
			bBlocked = false;
			return ETunerBurstAction::Unblock;
		}
	}
	return ETunerBurstAction::None;
}

ETunerBurstAction FTunerBurstGate::Reset()
{
	const bool bWasBlocked = bBlocked;
	*this = FTunerBurstGate();
	return bWasBlocked ? ETunerBurstAction::Unblock : ETunerBurstAction::None;
}

FTunerBurstSchedule TunerMakeBurstSchedule(const FTunerBurstParams& Params, int32 ShotCount, int32 TicksPerShot, double TickDeltaSecs)
{
	FTunerBurstSchedule Out;
	const double Dt = TickDeltaSecs > 0.0 ? TickDeltaSecs : 1.0 / 60.0;
	const int32 Step = FMath::Max(1, TicksPerShot);
	if (ShotCount <= 0)
	{
		return Out;
	}
	if (!Params.IsEnabled())
	{
		for (int32 i = 0; i < ShotCount; ++i)
		{
			Out.ShotTimesSecs.Add(static_cast<double>(i) * Step * Dt);
		}
		return Out;
	}

	FTunerBurstGate Gate;
	int64 Tick = 0;
	int64 LastShotTick = 0;
	int64 BurstStartTick = 0;
	// 안전 상한: 쿨다운 최대(점사 범위 밖 값이어도 끝나게) + 발 수만큼
	const int64 MaxTicks = static_cast<int64>(ShotCount) * (Step + FMath::CeilToInt64((Params.BurstCooldown + 1.0) / Dt) + 2);
	while (Out.ShotTimesSecs.Num() < ShotCount && Tick <= MaxTicks)
	{
		const double Now = Tick * Dt;
		if (Gate.ShotsInBurst == 0 && Gate.Phase == ETunerBurstPhase::Idle)
		{
			BurstStartTick = Tick;
		}
		Gate.OnCommit(Params, Now);
		Out.ShotTimesSecs.Add(Now);
		LastShotTick = Tick;
		if (Gate.Phase == ETunerBurstPhase::Firing)
		{
			Tick += Step;
			continue;
		}
		// 쿨다운: 같은 프레임 subsystem 틱부터 확인(탭 가정이라 입력은 떼어진 상태)
		int64 T = Tick;
		while (Gate.Phase == ETunerBurstPhase::Cooldown && T <= MaxTicks)
		{
			Gate.OnTick(Params, T * Dt, false);
			if (Gate.Phase == ETunerBurstPhase::Cooldown)
			{
				++T;
			}
		}
		Out.UnblockTimesSecs.Add(T * Dt);
		if (Out.FirstCycleSecs < 0.0)
		{
			Out.FirstCycleSecs = (T - BurstStartTick) * Dt;
		}
		Tick = FMath::Max(T + 1, LastShotTick + Step);
	}
	return Out;
}

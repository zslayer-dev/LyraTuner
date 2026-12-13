#include "TunerCombatProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerCombatProfile)

FTunerRecoilParams UTunerCombatProfile::ToRecoilParams() const
{
	FTunerRecoilParams Params;
	Params.VerticalKickDeg = VerticalKickDeg;
	Params.HorizontalKickDeg = HorizontalKickDeg;
	Params.FirstShotScale = FirstShotScale;
	Params.RecoveryDelay = RecoveryDelay;
	Params.RecoveryRateDegPerSec = RecoveryRateDegPerSec;
	Params.PatternSeed = PatternSeed;
	return Params;
}

FTunerBurstParams UTunerCombatProfile::ToBurstParams() const
{
	FTunerBurstParams Params;
	Params.BurstCount = BurstCount;
	Params.BurstCooldown = BurstCooldown;
	return Params;
}

bool UTunerCombatProfile::IsValidProfile(FString& OutError) const
{
	return FTunerRecoilModel::Validate(ToRecoilParams(), OutError)
		&& FTunerRecoilModel::ValidateBurst(BurstCount, BurstCooldown, OutError);
}

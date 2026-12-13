#include "TunerCombatProfileAccessor.h"

#include "TunerCombatProfile.h"
#include "TunerPropertyPathAccessor.h"
#include "TunerRecoilSim.h"
#include "TunerReflection.h"
#include "TunerStatDesc.h"

namespace LyraTunerCombatProfileAccessorImpl
{
	/** 대상이 전투 프로필 에셋인지 확인한다. */
	TValueOrError<void, FString> CheckTarget(const FTunerStatDesc& Desc)
	{
		TValueOrError<UObject*, FString> Loaded = LyraTuner::Reflection::LoadTargetObject(Desc.ObjectPath);
		if (Loaded.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s (no combat profile; recoil tuning is not available)"),
				*Desc.StatId.ToString(), *Loaded.GetError()));
		}
		if (!Cast<UTunerCombatProfile>(Loaded.GetValue()))
		{
			return MakeError(FString::Printf(TEXT("%s: %s is not a combat profile (%s)"), *Desc.StatId.ToString(), *Desc.ObjectPath,
				*Loaded.GetValue()->GetClass()->GetName()));
		}
		return MakeValue();
	}
}

FName FTunerCombatProfileAccessor::GetType() const
{
	return LyraTuner::Recoil::GetAccessorType();
}

TValueOrError<double, FString> FTunerCombatProfileAccessor::Read(const FTunerStatDesc& Desc) const
{
	TValueOrError<void, FString> Target = LyraTunerCombatProfileAccessorImpl::CheckTarget(Desc);
	if (Target.HasError())
	{
		return MakeError(Target.StealError());
	}
	return FTunerPropertyPathAccessor().Read(Desc);
}

TValueOrError<void, FString> FTunerCombatProfileAccessor::WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const
{
	TValueOrError<void, FString> Target = LyraTunerCombatProfileAccessorImpl::CheckTarget(Desc);
	if (Target.HasError())
	{
		return MakeError(Target.StealError());
	}
	return FTunerPropertyPathAccessor().WriteInMemory(Desc, NewValue);
}

#include "TunerCombatResolver.h"

#include "LyraTunerRuntimeLog.h"
#include "TunerCombatProfile.h"

ETunerParamRefresh TunerRefreshRecoilParams(const UTunerCombatProfile& Profile, bool bSameProfile,
	FTunerRecoilParams& InOutParams, FString& OutError)
{
	const FTunerRecoilParams Fresh = Profile.ToRecoilParams();
	if (!FTunerRecoilModel::Validate(Fresh, OutError))
	{
		return bSameProfile ? ETunerParamRefresh::KeptPrevious : ETunerParamRefresh::Rejected;
	}
	InOutParams = Fresh;
	return ETunerParamRefresh::Updated;
}

FTunerClassLookup::FTunerClassLookup(FString InClassPath)
	: ClassPath(MoveTemp(InClassPath))
{
}

UClass* FTunerClassLookup::Get()
{
	if (!Cached.IsValid() && !ClassPath.IsEmpty())
	{
		Cached = FindObject<UClass>(nullptr, *ClassPath);
		if (!Cached.IsValid() && !bWarned)
		{
			bWarned = true;
			UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] 클래스를 찾지 못함: %s (반동 적용 안 함)"), *ClassPath);
		}
	}
	return Cached.Get();
}

int32 FTunerCombatResolver::SetProfiles(TConstArrayView<const UTunerCombatProfile*> Profiles)
{
	ByClass.Reset();
	for (const UTunerCombatProfile* Profile : Profiles)
	{
		if (!Profile)
		{
			continue;
		}
		const FString ProfilePath = Profile->GetPathName();
		auto WarnOnce = [this, &ProfilePath](const FString& Why)
		{
			if (!WarnedProfiles.Contains(ProfilePath))
			{
				WarnedProfiles.Add(ProfilePath);
				UE_LOG(LogLyraTunerRuntime, Warning, TEXT("[Combat] 프로필 거부 %s: %s"), *ProfilePath, *Why);
			}
		};

		FString Error;
		if (!Profile->IsValidProfile(Error))
		{
			WarnOnce(Error);
			continue;
		}
		const FTopLevelAssetPath ClassPath = Profile->WeaponInstanceClass.ToSoftObjectPath().GetAssetPath();
		if (ClassPath.IsNull())
		{
			WarnOnce(TEXT("WeaponInstanceClass 비어 있음"));
			continue;
		}
		if (ByClass.Contains(ClassPath))
		{
			WarnOnce(FString::Printf(TEXT("%s 에 프로필이 이미 있음(먼저 찾은 것을 씀)"), *ClassPath.ToString()));
			continue;
		}
		ByClass.Add(ClassPath, Profile);
	}
	return ByClass.Num();
}

const UTunerCombatProfile* FTunerCombatResolver::Resolve(const UClass* AbilityClass, const UClass* RangedBaseClass, const UClass* SourceClass) const
{
	if (!AbilityClass || !RangedBaseClass || !AbilityClass->IsChildOf(RangedBaseClass))
	{
		return nullptr;
	}
	for (const UClass* Class = SourceClass; Class; Class = Class->GetSuperClass())
	{
		if (const TWeakObjectPtr<const UTunerCombatProfile>* Found = ByClass.Find(Class->GetClassPathName()))
		{
			return Found->Get();
		}
	}
	return nullptr;
}

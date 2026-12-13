#pragma once

#include "CoreMinimal.h"
#include "TunerRecoilModel.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTunerCombatProfile;

/**
 * 클래스 경로로 UClass를 찾는다(LyraGame에 의존하지 않기 위해). 못 찾으면 경고를 한 번만 남긴다.
 * 인스턴스마다 경고 상태를 가진다(테스트가 자기 인스턴스로 확인).
 */
class LYRATUNERRUNTIME_API FTunerClassLookup
{
public:
	/** UHT가 만드는 UObject 보조 생성자(FVTableHelper)용. 경로가 비어 있으면 Get()은 nullptr. */
	FTunerClassLookup() = default;
	explicit FTunerClassLookup(FString InClassPath);

	/** 찾은 클래스(캐시). 못 찾으면 nullptr, 첫 실패 때만 경고. */
	UClass* Get();

	bool HasWarned() const { return bWarned; }

private:
	FString ClassPath;
	TWeakObjectPtr<UClass> Cached;
	bool bWarned = false;
};

/** 커밋 때 프로필 값을 다시 읽은 결과(v0.7 S4 R1). */
enum class ETunerParamRefresh : uint8
{
	/** 프로필 값이 유효해 그 값으로 바꿈. */
	Updated,
	/** 같은 프로필인데 값이 잘못됨 -> 마지막 정상 값 유지. */
	KeptPrevious,
	/** 새 프로필인데 값이 잘못됨 -> 이 발은 반동 없음. */
	Rejected,
};

/**
 * 커밋마다 프로필 값을 다시 읽는다(같은 PIE에서 승인 적용값이 다음 발부터 반영되게).
 * bSameProfile = 직전 발과 같은 프로필인지. 값이 유효하면 InOutParams를 바꾸고 Updated.
 * 잘못된 값이면 InOutParams는 그대로 두고 OutError에 이유를 담아 KeptPrevious(같은 프로필) 또는 Rejected(새 프로필).
 */
LYRATUNERRUNTIME_API ETunerParamRefresh TunerRefreshRecoilParams(const UTunerCombatProfile& Profile, bool bSameProfile,
	FTunerRecoilParams& InOutParams, FString& OutError);

/**
 * 커밋한 어빌리티에 적용할 전투 프로필을 고른다(subsystem에서 분리해 자동화 테스트로 검증).
 * - 어빌리티 클래스가 원거리 GA 기준 클래스의 자식이 아니면 무시(재장전 등).
 * - 소스 객체(장비 인스턴스) 클래스부터 부모 쪽으로 올라가며 프로필을 찾는다. 없으면 nullptr(반동 0).
 * - 값이 잘못된 프로필은 등록하지 않는다(프로필마다 경고 1회).
 */
class LYRATUNERRUNTIME_API FTunerCombatResolver
{
public:
	/** 프로필 목록으로 클래스 -> 프로필 표를 다시 만든다. 등록한 개수를 돌려준다. */
	int32 SetProfiles(TConstArrayView<const UTunerCombatProfile*> Profiles);

	const UTunerCombatProfile* Resolve(const UClass* AbilityClass, const UClass* RangedBaseClass, const UClass* SourceClass) const;

	int32 NumProfiles() const { return ByClass.Num(); }

private:
	TMap<FTopLevelAssetPath, TWeakObjectPtr<const UTunerCombatProfile>> ByClass;
	/** 이미 경고한 프로필(경로). SetProfiles를 다시 불러도 같은 프로필은 다시 경고하지 않는다. */
	TSet<FString> WarnedProfiles;
};

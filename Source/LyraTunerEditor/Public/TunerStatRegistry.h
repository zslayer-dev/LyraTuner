#pragma once

#include "CoreMinimal.h"
#include "TunerStatDesc.h"

class ITunerStatAccessor;

/** 알려진 스탯 목록(v0.1은 하드코딩)과 이를 다루는 접근기. */
class LYRATUNEREDITOR_API FTunerStatRegistry
{
public:
	/** 기반 스탯 + 등록된 생성 무기 스탯(v0.6). 생성 무기 등록·해제 때 배열이 바뀌므로 Find 포인터를 그 너머로 들고 있지 않는다. */
	static const TArray<FTunerStatDesc>& GetAll();

	/** 생성 무기 스탯을 등록한다. 같은 StatId의 생성 스탯은 교체하고, 기반 스탯과 겹치면 건너뛴다. 등록한 개수. */
	static int32 RegisterGenerated(const TArray<FTunerStatDesc>& Descs);

	/** "<WeaponId>." 로 시작하는 생성 스탯을 해제한다(기반 스탯은 건드리지 않음). 해제한 개수. */
	static int32 UnregisterGenerated(const FString& WeaponId);

	/** 생성 무기 스탯이면 true. */
	static bool IsGenerated(FName StatId);

	/** 모르는 StatId면 nullptr. */
	static const FTunerStatDesc* Find(FName StatId);

	static void RegisterAccessor(const TSharedRef<ITunerStatAccessor>& Accessor);
	static void UnregisterAccessor(FName Type);

	/** 해당 종류의 접근기가 등록되지 않았으면 nullptr. */
	static TSharedPtr<ITunerStatAccessor> FindAccessor(FName Type);
};

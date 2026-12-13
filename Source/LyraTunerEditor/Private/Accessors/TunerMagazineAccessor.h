#pragma once

#include "TunerStatAccessor.h"

/**
 * 인벤토리 아이템 정의(ID_*) CDO의 InventoryFragment_SetStats.InitialItemStats에서 탄창 크기를 읽고 쓴다.
 * ObjectPath = 아이템 정의 BP 클래스 경로, PropertyPath = 맵 프로퍼티 이름("InitialItemStats").
 * 쓰기는 MagazineSize와 MagazineAmmo 태그를 같은 값으로 함께 바꾼다(새 아이템이 가득 찬 탄창으로 시작하도록).
 * GameplayTags 모듈에 링크하지 않도록 태그는 이름(FName)으로 비교한다.
 */
class FTunerMagazineAccessor : public ITunerStatAccessor
{
public:
	static const FName TypeName;
	static const FName MagazineSizeTag;
	static const FName MagazineAmmoTag;

	virtual FName GetType() const override { return TypeName; }
	virtual TValueOrError<double, FString> Read(const FTunerStatDesc& Desc) const override;
	virtual TValueOrError<void, FString> WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const override;

	/** 테스트용: 지정 태그 값을 읽는다(MagazineAmmo 확인). 태그가 없으면 오류. */
	static TValueOrError<double, FString> ReadTag(const FTunerStatDesc& Desc, FName TagName);
};

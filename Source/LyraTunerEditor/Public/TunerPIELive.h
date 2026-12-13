#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

struct FTunerStatDesc;

namespace LyraTuner::PIE
{
	/**
	 * PIE 월드 안에 있는, 스탯 대상 클래스(StatDesc.ObjectPath의 클래스)의 인스턴스. 에셋(CDO)은 제외.
	 * 무기 인스턴스는 장착할 때 클래스 기본값을 복사해 만들어지므로, 에셋을 바꿔도 이미 들고 있는 무기에는 반영되지 않는다.
	 */
	LYRATUNEREDITOR_API TArray<UObject*> FindPIEInstances(const FTunerStatDesc& Desc);

	/**
	 * PIE 중이면 PIE 안 인스턴스에 값을 바로 넣는다(서버·클라 모두). PIE가 아니면 0.
	 * 프로퍼티 경로 스탯 중 '재장착 필요'(ReEquipWeapon)만 지원한다. 데미지(GE)는 적용 때마다 클래스 값을 읽어 이미 반영되고,
	 * 탄창은 새 아이템에만 반영되므로 넣지 않는다.
	 * @return 넣은 인스턴스 수.
	 */
	LYRATUNEREDITOR_API TValueOrError<int32, FString> PushToPIEInstances(const FTunerStatDesc& Desc, double Value);

	/** 인스턴스(예: PIE 무기)에서 스탯 값을 읽는다. 프로퍼티 경로 스탯만. */
	LYRATUNEREDITOR_API TValueOrError<double, FString> ReadStatOnObject(const UObject* Object, const FTunerStatDesc& Desc);
}

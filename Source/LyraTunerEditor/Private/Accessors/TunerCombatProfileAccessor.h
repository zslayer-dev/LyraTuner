#pragma once

#include "TunerStatAccessor.h"

/**
 * v0.7 반동 스탯 접근기(AccessorType "CombatProfile"). 대상은 전투 프로필 에셋 객체(ObjectPath = /LyraTuner/Combat/CP_<Id>.CP_<Id>),
 * PropertyPath는 프로필 프로퍼티 이름. 대상이 UTunerCombatProfile이 아니면 거부하고, 맞으면 읽기·쓰기는
 * PropertyPath 접근기와 같은 순서(트랜잭션 -> Modify -> PreEditChange -> 쓰기 -> PostEditChange)로 한다.
 */
class FTunerCombatProfileAccessor : public ITunerStatAccessor
{
public:
	virtual FName GetType() const override;
	virtual TValueOrError<double, FString> Read(const FTunerStatDesc& Desc) const override;
	virtual TValueOrError<void, FString> WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const override;
};

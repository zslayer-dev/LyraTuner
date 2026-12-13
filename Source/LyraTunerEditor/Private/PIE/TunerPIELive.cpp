#include "TunerPIELive.h"

#include "Accessors/TunerPropertyPathAccessor.h"
#include "Editor.h"
#include "Engine/World.h"
#include "TunerReflection.h"
#include "TunerStatDesc.h"
#include "UObject/UObjectIterator.h"

namespace LyraTuner::PIE
{
namespace LiveDetail
{
	bool IsPIEWorld(const UWorld* World)
	{
		return World && World->WorldType == EWorldType::PIE;
	}

	/** StatDesc.ObjectPath가 가리키는 클래스(경로가 클래스면 그 클래스, 오브젝트면 그 오브젝트의 클래스). */
	UClass* FindTargetClass(const FTunerStatDesc& Desc)
	{
		TValueOrError<UObject*, FString> Loaded = Reflection::LoadTargetObject(Desc.ObjectPath);
		return Loaded.HasValue() && Loaded.GetValue() ? Loaded.GetValue()->GetClass() : nullptr;
	}
}

TArray<UObject*> FindPIEInstances(const FTunerStatDesc& Desc)
{
	TArray<UObject*> Out;
	UClass* Class = LiveDetail::FindTargetClass(Desc);
	if (!Class || !GEditor || !GEditor->IsPlaySessionInProgress())
	{
		return Out;
	}
	for (TObjectIterator<UObject> It; It; ++It)
	{
		UObject* Obj = *It;
		// 정확히 같은 클래스만(자식 BP는 기본값이 다를 수 있음). 장비 인스턴스의 outer는 폰 → 레벨 → 월드.
		if (Obj->GetClass() == Class && IsValid(Obj) && !Obj->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)
			&& LiveDetail::IsPIEWorld(Obj->GetTypedOuter<UWorld>()))
		{
			Out.Add(Obj);
		}
	}
	return Out;
}

TValueOrError<int32, FString> PushToPIEInstances(const FTunerStatDesc& Desc, double Value)
{
	if (!GEditor || !GEditor->IsPlaySessionInProgress())
	{
		return MakeValue(0);
	}
	if (Desc.AccessorType != FTunerPropertyPathAccessor::TypeName || Desc.PostApply != ETunerPostApplyAction::ReEquipWeapon)
	{
		return MakeError(FString::Printf(TEXT("%s는 PIE 즉시 반영 대상이 아님(프로퍼티 경로·재장착 스탯만)"), *Desc.StatId.ToString()));
	}
	int32 Count = 0;
	for (UObject* Obj : FindPIEInstances(Desc))
	{
		TValueOrError<double, FString> Written = FTunerPropertyPathAccessor::WriteOnObject(Obj, Desc.PropertyPath, Value);
		if (Written.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), *Obj->GetPathName(), *Written.GetError()));
		}
		if (!FMath::IsNearlyEqual(Written.GetValue(), Value, 1.0e-5))
		{
			return MakeError(FString::Printf(TEXT("%s: 넣은 값 %f, 다시 읽은 값 %f"), *Obj->GetPathName(), Value, Written.GetValue()));
		}
		++Count;
	}
	return MakeValue(Count);
}

TValueOrError<double, FString> ReadStatOnObject(const UObject* Object, const FTunerStatDesc& Desc)
{
	if (Desc.AccessorType != FTunerPropertyPathAccessor::TypeName)
	{
		return MakeError(FString::Printf(TEXT("%s는 프로퍼티 경로 스탯이 아님"), *Desc.StatId.ToString()));
	}
	return FTunerPropertyPathAccessor::ReadOnObject(Object, Desc.PropertyPath);
}
}

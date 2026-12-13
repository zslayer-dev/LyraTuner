#include "TunerReflection.h"

#include "Curves/CurveFloat.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

TValueOrError<UObject*, FString> LyraTuner::Reflection::LoadTargetObject(const FString& ObjectPath)
{
	UObject* Loaded = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Loaded)
	{
		return MakeError(FString::Printf(TEXT("Object not found: %s"), *ObjectPath));
	}

	// 클래스 경로면 CDO를 대상으로 한다.
	if (const UClass* Class = Cast<UClass>(Loaded))
	{
		return MakeValue(Class->GetDefaultObject());
	}
	return MakeValue(Loaded);
}

TValueOrError<void, FString> LyraTuner::Reflection::ReadCurve(const UObject* Owner, const TCHAR* Name, FRichCurve& OutCurve)
{
	const FStructProperty* Prop = FindFProperty<FStructProperty>(Owner->GetClass(), Name);
	if (!Prop || Prop->Struct != FRuntimeFloatCurve::StaticStruct())
	{
		return MakeError(FString::Printf(TEXT("FRuntimeFloatCurve '%s' not found on %s"), Name, *Owner->GetClass()->GetName()));
	}

	const FRuntimeFloatCurve* Curve = Prop->ContainerPtrToValuePtr<FRuntimeFloatCurve>(Owner);
	const FRichCurve* Rich = Curve->GetRichCurveConst();
	if (!Rich)
	{
		return MakeError(FString::Printf(TEXT("Curve '%s' has no data"), Name));
	}
	OutCurve = *Rich;
	return MakeValue();
}

TValueOrError<double, FString> LyraTuner::Reflection::ReadNumber(const UObject* Owner, const TCHAR* Name)
{
	const FNumericProperty* Prop = FindFProperty<FNumericProperty>(Owner->GetClass(), Name);
	if (!Prop || Prop->IsEnum())
	{
		return MakeError(FString::Printf(TEXT("Numeric property '%s' not found on %s"), Name, *Owner->GetClass()->GetName()));
	}

	const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Owner);
	return MakeValue(Prop->IsFloatingPoint()
		? Prop->GetFloatingPointPropertyValue(ValuePtr)
		: static_cast<double>(Prop->GetSignedIntPropertyValue(ValuePtr)));
}

TValueOrError<TOptional<double>, FString> LyraTuner::Reflection::ReadTagMapValue(const UObject* Owner, const TCHAR* MapName, FName TagName)
{
	const FMapProperty* MapProp = FindFProperty<FMapProperty>(Owner->GetClass(), MapName);
	const FStructProperty* KeyProp = MapProp ? CastField<FStructProperty>(MapProp->KeyProp) : nullptr;
	const FNumericProperty* ValueProp = MapProp ? CastField<FNumericProperty>(MapProp->ValueProp) : nullptr;
	const FNameProperty* TagNameProp = KeyProp ? FindFProperty<FNameProperty>(KeyProp->Struct, TEXT("TagName")) : nullptr;
	if (!TagNameProp || !ValueProp || ValueProp->IsEnum())
	{
		return MakeError(FString::Printf(TEXT("TMap<GameplayTag, number> '%s' not found on %s"), MapName, *Owner->GetClass()->GetName()));
	}

	FScriptMapHelper Helper(MapProp, MapProp->ContainerPtrToValuePtr<void>(Owner));
	for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
	{
		if (!Helper.IsValidIndex(Index))
		{
			continue;
		}
		if (TagNameProp->GetPropertyValue_InContainer(Helper.GetKeyPtr(Index)) == TagName)
		{
			const void* ValuePtr = Helper.GetValuePtr(Index);
			return MakeValue(TOptional<double>(ValueProp->IsFloatingPoint()
				? ValueProp->GetFloatingPointPropertyValue(ValuePtr)
				: static_cast<double>(ValueProp->GetSignedIntPropertyValue(ValuePtr))));
		}
	}
	return MakeValue(TOptional<double>());
}

#include "TunerPropertyPathAccessor.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ScopedTransaction.h"
#include "TunerReflection.h"
#include "TunerStatDesc.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

const FName FTunerPropertyPathAccessor::TypeName(TEXT("PropertyPath"));

namespace
{
	/** 경로 끝의 숫자 프로퍼티와 그 값이 들어 있는 메모리 주소. */
	struct FResolvedProperty
	{
		UObject* Owner = nullptr;
		/** Owner 클래스에 바로 붙은 첫 단계 프로퍼티. PreEditChange·MemberProperty에 쓴다. */
		FProperty* TopProperty = nullptr;
		FNumericProperty* Property = nullptr;
		void* ValuePtr = nullptr;
	};

	/** 경로 조각 "Name" 또는 "Name[i]"를 나눈다. 인덱스가 없으면 OutIndex = INDEX_NONE. 형식이 틀리면 false. */
	bool ParseSegment(const FString& Segment, FString& OutName, int32& OutIndex)
	{
		OutIndex = INDEX_NONE;
		int32 Open = INDEX_NONE;
		if (!Segment.FindChar(TEXT('['), Open))
		{
			OutName = Segment;
			return !OutName.IsEmpty() && !OutName.Contains(TEXT("]"));
		}
		if (Open == 0 || !Segment.EndsWith(TEXT("]")))
		{
			return false;
		}
		OutName = Segment.Left(Open);
		const FString Digits = Segment.Mid(Open + 1, Segment.Len() - Open - 2);
		if (Digits.IsEmpty() || Digits.Len() > 9)
		{
			return false;
		}
		for (const TCHAR C : Digits)
		{
			if (!FChar::IsDigit(C))
			{
				return false;
			}
		}
		OutIndex = FCString::Atoi(*Digits);
		return true;
	}

	/** Owner에서 점 구분 경로를 따라 숫자 프로퍼티를 찾는다. */
	TValueOrError<FResolvedProperty, FString> ResolveOn(UObject* Owner, const FString& PropertyPath)
	{
		if (!Owner)
		{
			return MakeError(FString(TEXT("Null object")));
		}
		TArray<FString> Segments;
		PropertyPath.ParseIntoArray(Segments, TEXT("."));
		if (Segments.IsEmpty())
		{
			return MakeError(FString::Printf(TEXT("Empty PropertyPath on %s"), *Owner->GetName()));
		}
		const FString& DescPath = PropertyPath;

		const UStruct* Struct = Owner->GetClass();
		void* Container = Owner;
		FProperty* TopProperty = nullptr;
		for (int32 Index = 0; Index < Segments.Num(); ++Index)
		{
			FString Name;
			int32 ArrayIndex = INDEX_NONE;
			if (!ParseSegment(Segments[Index], Name, ArrayIndex))
			{
				return MakeError(FString::Printf(TEXT("Malformed path segment '%s' in %s"), *Segments[Index], *DescPath));
			}

			FProperty* Prop = FindFProperty<FProperty>(Struct, *Name);
			if (!Prop)
			{
				return MakeError(FString::Printf(TEXT("Property '%s' not found on %s"), *Name, *Struct->GetName()));
			}
			if (Index == 0)
			{
				TopProperty = Prop;
			}

			void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Container);

			// 동적 배열이면 인덱스로 원소에 들어가고, 이후에는 원소 타입(Inner)으로 계속한다.
			if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
			{
				if (ArrayIndex == INDEX_NONE)
				{
					return MakeError(FString::Printf(TEXT("'%s' is an array; use %s[i]"), *Name, *Name));
				}
				FScriptArrayHelper Helper(ArrayProp, ValuePtr);
				if (!Helper.IsValidIndex(ArrayIndex))
				{
					return MakeError(FString::Printf(TEXT("Index %d out of range for '%s' (Num = %d)"), ArrayIndex, *Name, Helper.Num()));
				}
				ValuePtr = Helper.GetRawPtr(ArrayIndex);
				Prop = ArrayProp->Inner;
			}
			else if (ArrayIndex != INDEX_NONE)
			{
				return MakeError(FString::Printf(TEXT("'%s' is not an array; cannot index [%d]"), *Name, ArrayIndex));
			}
			const bool bLast = (Index == Segments.Num() - 1);
			if (!bLast)
			{
				const FStructProperty* StructProp = CastField<FStructProperty>(Prop);
				if (!StructProp)
				{
					return MakeError(FString::Printf(TEXT("'%s' is not a struct; cannot continue path %s"), *Segments[Index], *DescPath));
				}
				Struct = StructProp->Struct;
				Container = ValuePtr;
				continue;
			}

			FNumericProperty* Numeric = CastField<FNumericProperty>(Prop);
			if (!Numeric || Numeric->IsEnum())
			{
				return MakeError(FString::Printf(TEXT("'%s' is not a numeric property"), *Segments[Index]));
			}
			return MakeValue(FResolvedProperty{ Owner, TopProperty, Numeric, ValuePtr });
		}

		return MakeError(FString(TEXT("Unreachable")));
	}

	TValueOrError<FResolvedProperty, FString> Resolve(const FTunerStatDesc& Desc)
	{
		TValueOrError<UObject*, FString> Loaded = LyraTuner::Reflection::LoadTargetObject(Desc.ObjectPath);
		if (Loaded.HasError())
		{
			return MakeError(Loaded.StealError());
		}
		return ResolveOn(Loaded.GetValue(), Desc.PropertyPath);
	}

	double ReadValue(const FResolvedProperty& R)
	{
		return R.Property->IsFloatingPoint()
			? R.Property->GetFloatingPointPropertyValue(R.ValuePtr)
			: static_cast<double>(R.Property->GetSignedIntPropertyValue(R.ValuePtr));
	}
}

TValueOrError<double, FString> FTunerPropertyPathAccessor::Read(const FTunerStatDesc& Desc) const
{
	TValueOrError<FResolvedProperty, FString> Resolved = Resolve(Desc);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}

	const FResolvedProperty& R = Resolved.GetValue();
	const double Value = R.Property->IsFloatingPoint()
		? R.Property->GetFloatingPointPropertyValue(R.ValuePtr)
		: static_cast<double>(R.Property->GetSignedIntPropertyValue(R.ValuePtr));
	return MakeValue(Value);
}

TValueOrError<void, FString> FTunerPropertyPathAccessor::WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const
{
	TValueOrError<FResolvedProperty, FString> Resolved = Resolve(Desc);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}

	const FResolvedProperty& R = Resolved.GetValue();
	if (!R.Property->IsFloatingPoint() && FMath::Frac(NewValue) != 0.0)
	{
		return MakeError(FString::Printf(TEXT("%s is an integer property; %g is not an integer"), *Desc.StatId.ToString(), NewValue));
	}

	// 에디터에서 손으로 값을 바꿀 때와 같은 순서: 트랜잭션 → Modify → PreEditChange → 쓰기 → PostEditChange.
	const FScopedTransaction Transaction(FText::Format(
		NSLOCTEXT("LyraTuner", "WriteStatTransaction", "LyraTuner: {0}"), FText::FromName(Desc.StatId)));

	R.Owner->Modify();
	R.Owner->PreEditChange(R.TopProperty);

	if (R.Property->IsFloatingPoint())
	{
		R.Property->SetFloatingPointPropertyValue(R.ValuePtr, NewValue);
	}
	else
	{
		R.Property->SetIntPropertyValue(R.ValuePtr, static_cast<int64>(NewValue));
	}

	FPropertyChangedEvent ChangedEvent(R.Property, EPropertyChangeType::ValueSet);
	ChangedEvent.SetActiveMemberProperty(R.TopProperty);
	R.Owner->PostEditChangeProperty(ChangedEvent);

	// BP 생성 클래스의 CDO면 BP를 수정됨으로 표시하고 레벨의 인스턴스에 반영한다.
	if (R.Owner->HasAnyFlags(RF_ClassDefaultObject))
	{
		if (UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(R.Owner->GetClass()))
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint, ChangedEvent);
			FBlueprintEditorUtils::PostEditChangeBlueprintActors(Blueprint);
		}
	}

	return MakeValue();
}

TValueOrError<double, FString> FTunerPropertyPathAccessor::ReadOnObject(const UObject* Object, const FString& PropertyPath)
{
	// ResolveOn은 쓰기용 포인터를 돌려주지만 여기서는 읽기만 한다.
	TValueOrError<FResolvedProperty, FString> Resolved = ResolveOn(const_cast<UObject*>(Object), PropertyPath);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}
	return MakeValue(ReadValue(Resolved.GetValue()));
}

TValueOrError<double, FString> FTunerPropertyPathAccessor::WriteOnObject(UObject* Object, const FString& PropertyPath, double NewValue)
{
	if (Object && Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return MakeError(FString::Printf(TEXT("%s is an asset default; use WriteInMemory"), *Object->GetName()));
	}
	TValueOrError<FResolvedProperty, FString> Resolved = ResolveOn(Object, PropertyPath);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}
	const FResolvedProperty& R = Resolved.GetValue();
	if (R.Property->IsFloatingPoint())
	{
		R.Property->SetFloatingPointPropertyValue(R.ValuePtr, NewValue);
	}
	else
	{
		R.Property->SetIntPropertyValue(R.ValuePtr, FMath::RoundToInt64(NewValue));
	}
	return MakeValue(ReadValue(R));
}

#include "TunerMagazineAccessor.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ScopedTransaction.h"
#include "TunerReflection.h"
#include "TunerStatDesc.h"
#include "UObject/UnrealType.h"

const FName FTunerMagazineAccessor::TypeName(TEXT("MagazineStats"));
const FName FTunerMagazineAccessor::MagazineSizeTag(TEXT("Lyra.ShooterGame.Weapon.MagazineSize"));
const FName FTunerMagazineAccessor::MagazineAmmoTag(TEXT("Lyra.ShooterGame.Weapon.MagazineAmmo"));

namespace LyraTuner::MagazineDetail
{
	/** 아이템 정의 CDO 안의 SetStats 프래그먼트와 그 태그 맵. */
	struct FMagazineTarget
	{
		UObject* ItemCDO = nullptr;
		UObject* Fragment = nullptr;
		FMapProperty* MapProp = nullptr;
		const FNameProperty* TagNameProp = nullptr;
		const FNumericProperty* ValueProp = nullptr;
	};

	TValueOrError<FMagazineTarget, FString> Resolve(const FTunerStatDesc& Desc)
	{
		TValueOrError<UObject*, FString> Loaded = Reflection::LoadTargetObject(Desc.ObjectPath);
		if (Loaded.HasError())
		{
			return MakeError(Loaded.StealError());
		}
		FMagazineTarget T;
		T.ItemCDO = Loaded.GetValue();

		// ULyraInventoryItemDefinition::Fragments (Instanced TArray). LyraGame에 링크하지 않으므로 리플렉션으로 찾는다.
		const FArrayProperty* FragmentsProp = FindFProperty<FArrayProperty>(T.ItemCDO->GetClass(), TEXT("Fragments"));
		const FObjectPropertyBase* Inner = FragmentsProp ? CastField<FObjectPropertyBase>(FragmentsProp->Inner) : nullptr;
		if (!Inner)
		{
			return MakeError(FString::Printf(TEXT("Fragments array not found on %s"), *T.ItemCDO->GetClass()->GetName()));
		}
		FScriptArrayHelper Helper(FragmentsProp, FragmentsProp->ContainerPtrToValuePtr<void>(T.ItemCDO));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			UObject* Fragment = Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index));
			if (Fragment && Fragment->GetClass()->GetName() == TEXT("InventoryFragment_SetStats"))
			{
				T.Fragment = Fragment;
				break;
			}
		}
		if (!T.Fragment)
		{
			return MakeError(FString::Printf(TEXT("InventoryFragment_SetStats not found on %s"), *Desc.ObjectPath));
		}

		T.MapProp = FindFProperty<FMapProperty>(T.Fragment->GetClass(), *Desc.PropertyPath);
		const FStructProperty* KeyProp = T.MapProp ? CastField<FStructProperty>(T.MapProp->KeyProp) : nullptr;
		T.ValueProp = T.MapProp ? CastField<FNumericProperty>(T.MapProp->ValueProp) : nullptr;
		T.TagNameProp = KeyProp ? FindFProperty<FNameProperty>(KeyProp->Struct, TEXT("TagName")) : nullptr;
		if (!T.TagNameProp || !T.ValueProp || !T.ValueProp->IsInteger() || T.ValueProp->IsEnum())
		{
			return MakeError(FString::Printf(TEXT("TMap<GameplayTag, int> '%s' not found on %s"), *Desc.PropertyPath, *T.Fragment->GetClass()->GetName()));
		}
		return MakeValue(T);
	}

	/** 태그 이름이 같은 항목의 값 주소. 없으면 nullptr. */
	void* FindValuePtr(const FMagazineTarget& T, FName TagName)
	{
		FScriptMapHelper Helper(T.MapProp, T.MapProp->ContainerPtrToValuePtr<void>(T.Fragment));
		for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
		{
			if (Helper.IsValidIndex(Index) && T.TagNameProp->GetPropertyValue_InContainer(Helper.GetKeyPtr(Index)) == TagName)
			{
				return Helper.GetValuePtr(Index);
			}
		}
		return nullptr;
	}
}

TValueOrError<double, FString> FTunerMagazineAccessor::ReadTag(const FTunerStatDesc& Desc, FName TagName)
{
	using namespace LyraTuner::MagazineDetail;
	TValueOrError<FMagazineTarget, FString> Resolved = Resolve(Desc);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}
	const void* ValuePtr = FindValuePtr(Resolved.GetValue(), TagName);
	if (!ValuePtr)
	{
		return MakeError(FString::Printf(TEXT("Tag %s not in %s"), *TagName.ToString(), *Desc.ObjectPath));
	}
	return MakeValue(static_cast<double>(Resolved.GetValue().ValueProp->GetSignedIntPropertyValue(ValuePtr)));
}

TValueOrError<double, FString> FTunerMagazineAccessor::Read(const FTunerStatDesc& Desc) const
{
	return ReadTag(Desc, MagazineSizeTag);
}

TValueOrError<void, FString> FTunerMagazineAccessor::WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const
{
	using namespace LyraTuner::MagazineDetail;
	if (FMath::Frac(NewValue) != 0.0)
	{
		return MakeError(FString::Printf(TEXT("%s is an integer stat; %g is not an integer"), *Desc.StatId.ToString(), NewValue));
	}
	TValueOrError<FMagazineTarget, FString> Resolved = Resolve(Desc);
	if (Resolved.HasError())
	{
		return MakeError(Resolved.StealError());
	}
	const FMagazineTarget& T = Resolved.GetValue();
	void* SizePtr = FindValuePtr(T, MagazineSizeTag);
	void* AmmoPtr = FindValuePtr(T, MagazineAmmoTag);
	if (!SizePtr || !AmmoPtr)
	{
		return MakeError(FString::Printf(TEXT("%s needs both MagazineSize and MagazineAmmo tags"), *Desc.ObjectPath));
	}

	// 에디터에서 손으로 바꿀 때와 같은 순서. 값이 든 오브젝트는 CDO의 인스턴스 서브오브젝트(프래그먼트)다.
	const FScopedTransaction Transaction(FText::Format(
		NSLOCTEXT("LyraTuner", "WriteMagazineTransaction", "LyraTuner: {0}"), FText::FromName(Desc.StatId)));

	T.Fragment->Modify();
	T.Fragment->PreEditChange(T.MapProp);
	T.ValueProp->SetIntPropertyValue(SizePtr, static_cast<int64>(NewValue));
	T.ValueProp->SetIntPropertyValue(AmmoPtr, static_cast<int64>(NewValue));
	FPropertyChangedEvent ChangedEvent(T.MapProp, EPropertyChangeType::ValueSet);
	T.Fragment->PostEditChangeProperty(ChangedEvent);

	if (UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(T.ItemCDO->GetClass()))
	{
		FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
	}
	return MakeValue();
}

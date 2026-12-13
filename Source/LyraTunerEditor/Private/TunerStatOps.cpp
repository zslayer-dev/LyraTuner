#include "TunerStatOps.h"

#include "TunerStatAccessor.h"
#include "TunerStatDesc.h"
#include "TunerStatRegistry.h"

namespace LyraTuner
{
	namespace
	{
		/** StatId에 해당하는 설명과 접근기를 함께 찾는다. */
		TValueOrError<TPair<const FTunerStatDesc*, TSharedPtr<ITunerStatAccessor>>, FString> FindStat(FName StatId)
		{
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
			if (!Desc)
			{
				return MakeError(FString::Printf(TEXT("Unknown stat: %s"), *StatId.ToString()));
			}

			TSharedPtr<ITunerStatAccessor> Accessor = FTunerStatRegistry::FindAccessor(Desc->AccessorType);
			if (!Accessor)
			{
				return MakeError(FString::Printf(TEXT("No accessor registered for type %s"), *Desc->AccessorType.ToString()));
			}

			return MakeValue(MakeTuple(Desc, Accessor));
		}
	}

	TValueOrError<double, FString> ReadStat(FName StatId)
	{
		auto Found = FindStat(StatId);
		if (Found.HasError())
		{
			return MakeError(Found.StealError());
		}
		return Found.GetValue().Value->Read(*Found.GetValue().Key);
	}

	TValueOrError<TArray<FTunerStatValue>, FString> GetAllStats()
	{
		TArray<FTunerStatValue> Result;
		for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
		{
			TValueOrError<double, FString> Value = ReadStat(Desc.StatId);
			if (Value.HasError())
			{
				return MakeError(Value.StealError());
			}
			FTunerStatValue& Entry = Result.AddDefaulted_GetRef();
			Entry.Stat = Desc;
			Entry.CurrentValue = Value.GetValue();
		}
		return MakeValue(MoveTemp(Result));
	}

	TValueOrError<void, FString> CheckValue(const FTunerStatDesc& Desc, double Value)
	{
		if (!FMath::IsFinite(Value))
		{
			return MakeError(FString::Printf(TEXT("%s: value is not finite"), *Desc.StatId.ToString()));
		}
		if (!Desc.IsInRange(Value))
		{
			return MakeError(FString::Printf(TEXT("%s: %g is out of range [%g, %g]"),
				*Desc.StatId.ToString(), Value, Desc.Min, Desc.Max));
		}
		if (Desc.bInteger && FMath::Frac(Value) != 0.0)
		{
			return MakeError(FString::Printf(TEXT("%s: %g is not an integer (integer stat)"), *Desc.StatId.ToString(), Value));
		}
		return MakeValue();
	}

	TValueOrError<void, FString> WriteStatInMemory(FName StatId, double NewValue)
	{
		auto Found = FindStat(StatId);
		if (Found.HasError())
		{
			return MakeError(Found.StealError());
		}

		const FTunerStatDesc& Desc = *Found.GetValue().Key;
		TValueOrError<void, FString> Check = CheckValue(Desc, NewValue);
		if (Check.HasError())
		{
			return MakeError(Check.StealError());
		}
		return Found.GetValue().Value->WriteInMemory(Desc, NewValue);
	}

	FString DescribePostApply(ETunerPostApplyAction Action)
	{
		switch (Action)
		{
		case ETunerPostApplyAction::None:
			return TEXT("즉시 반영 (다음 사격부터)");
		case ETunerPostApplyAction::ReEquipWeapon:
			return TEXT("무기를 다시 장착해야 반영 (PIE 중이면 무기 교체 또는 PIE 재시작)");
		case ETunerPostApplyAction::NewItemOnly:
			return TEXT("새로 생성된 아이템부터 반영 (이미 가진 무기는 그대로)");
		default:
			return TEXT("알 수 없음");
		}
	}
}

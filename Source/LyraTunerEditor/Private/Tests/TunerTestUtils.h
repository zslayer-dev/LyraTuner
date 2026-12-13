#pragma once

#include "CoreMinimal.h"
#include "Engine/Blueprint.h"
#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "UObject/Package.h"

/**
 * 테스트가 에디터 메모리의 스탯 값을 바꿔도 범위를 벗어날 때 원래대로 되돌린다.
 * 값, BP 상태(Status), 패키지 dirty 플래그를 복원한다. 저장은 하지 않는다.
 */
class FScopedStatRestore
{
public:
	explicit FScopedStatRestore(FName InStatId)
		: StatId(InStatId)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
		TValueOrError<double, FString> Read = LyraTuner::ReadStat(StatId);
		if (!Desc || Read.HasError())
		{
			return;
		}
		OriginalValue = Read.GetValue();

		if (UClass* Class = LoadObject<UClass>(nullptr, *Desc->ObjectPath))
		{
			Blueprint = UBlueprint::GetBlueprintFromClass(Class);
		}
		if (Blueprint)
		{
			OriginalStatus = Blueprint->Status;
			bWasDirty = Blueprint->GetPackage()->IsDirty();
		}
		bValid = true;
	}

	~FScopedStatRestore()
	{
		if (!bValid)
		{
			return;
		}
		(void)LyraTuner::WriteStatInMemory(StatId, OriginalValue);
		if (Blueprint)
		{
			Blueprint->Status = OriginalStatus;
			if (!bWasDirty)
			{
				Blueprint->GetPackage()->SetDirtyFlag(false);
			}
		}
	}

	bool IsValid() const { return bValid; }
	double GetOriginalValue() const { return OriginalValue; }
	UBlueprint* GetBlueprint() const { return Blueprint; }

private:
	FName StatId;
	double OriginalValue = 0.0;
	UBlueprint* Blueprint = nullptr;
	EBlueprintStatus OriginalStatus = BS_Unknown;
	bool bWasDirty = false;
	bool bValid = false;
};

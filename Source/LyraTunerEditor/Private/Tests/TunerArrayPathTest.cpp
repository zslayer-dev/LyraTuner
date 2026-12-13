#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "TunerStatAccessor.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const TCHAR* RifleGEPath = TEXT("/ShooterCore/Weapons/Rifle/GE_Damage_RifleAuto.GE_Damage_RifleAuto_C");

	/** 레지스트리 밖에서 임의 경로를 시험하기 위한 StatDesc. */
	FTunerStatDesc MakeDesc(const TCHAR* PropertyPath)
	{
		FTunerStatDesc Desc;
		Desc.StatId = TEXT("Test.ArrayPath");
		Desc.AccessorType = TEXT("PropertyPath");
		Desc.ObjectPath = RifleGEPath;
		Desc.PropertyPath = PropertyPath;
		Desc.Min = 0.0;
		Desc.Max = 1000.0;
		return Desc;
	}
}

// 배열 인덱스 경로: 데미지 GE 값 읽기, 잘못된 경로 거부, 메모리 쓰기·Undo. 저장하지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerArrayPathTest, "LyraTuner.Accessor.ArrayPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerArrayPathTest::RunTest(const FString& Parameters)
{
	TSharedPtr<ITunerStatAccessor> Accessor = FTunerStatRegistry::FindAccessor(TEXT("PropertyPath"));
	if (!TestTrue(TEXT("PropertyPath accessor registered"), Accessor.IsValid()))
	{
		return false;
	}

	// 1) 레지스트리 데미지 스탯 읽기.
	TValueOrError<double, FString> Rifle = LyraTuner::ReadStat(TEXT("Rifle.Damage"));
	TestTrue(TEXT("Rifle damage 12"), Rifle.HasValue() && FMath::IsNearlyEqual(Rifle.GetValue(), 12.0, 1.0e-4));
	TValueOrError<double, FString> Pistol = LyraTuner::ReadStat(TEXT("Pistol.Damage"));
	TestTrue(TEXT("Pistol damage 18"), Pistol.HasValue() && FMath::IsNearlyEqual(Pistol.GetValue(), 18.0, 1.0e-4));
	if (Rifle.HasError())
	{
		AddError(Rifle.GetError());
	}
	if (Pistol.HasError())
	{
		AddError(Pistol.GetError());
	}

	const FTunerStatDesc* RifleDesc = FTunerStatRegistry::Find(TEXT("Rifle.Damage"));
	if (TestNotNull(TEXT("Rifle.Damage registered"), RifleDesc))
	{
		TestEqual(TEXT("Rifle.Damage min"), RifleDesc->Min, 6.0);
		TestEqual(TEXT("Rifle.Damage max"), RifleDesc->Max, 30.0);
		TestTrue(TEXT("Rifle.Damage PostApply None"), RifleDesc->PostApply == ETunerPostApplyAction::None);
	}

	// 2) 잘못된 경로는 오류.
	for (const TCHAR* Bad : {
		TEXT("Executions.CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value"),      // 배열인데 인덱스 없음
		TEXT("Executions[5].CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value"),   // 범위 밖
		TEXT("Executions[0].CalculationModifiers[0].ModifierMagnitude[0].ScalableFloatMagnitude.Value"), // 배열 아님
		TEXT("Executions[x].CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value"),   // 형식 오류
		TEXT("Executions[0.CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value"),    // 괄호 안 닫힘
		TEXT("Executions[-1].CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value"),  // 음수
	})
	{
		TestTrue(*FString::Printf(TEXT("Rejected: %s"), Bad), Accessor->Read(MakeDesc(Bad)).HasError());
	}

	// 3) 메모리 쓰기 → 읽기 → Undo. 끝나면 값·BP 상태·dirty 복원.
	{
		FScopedStatRestore Restore(TEXT("Rifle.Damage"));
		if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()) || !TestNotNull(TEXT("GE Blueprint"), Restore.GetBlueprint()))
		{
			return false;
		}

		TValueOrError<void, FString> Write = LyraTuner::WriteStatInMemory(TEXT("Rifle.Damage"), 15.0);
		if (Write.HasError())
		{
			AddError(Write.GetError());
			return false;
		}
		TValueOrError<double, FString> After = LyraTuner::ReadStat(TEXT("Rifle.Damage"));
		TestTrue(TEXT("Read after write 15"), After.HasValue() && FMath::IsNearlyEqual(After.GetValue(), 15.0, 1.0e-4));
		TestTrue(TEXT("GE package dirty"), Restore.GetBlueprint()->GetPackage()->IsDirty());
		TestTrue(TEXT("Out of range rejected"), LyraTuner::WriteStatInMemory(TEXT("Rifle.Damage"), 40.0).HasError());

		TestTrue(TEXT("UndoTransaction succeeded"), GEditor->UndoTransaction());
		TValueOrError<double, FString> Undone = LyraTuner::ReadStat(TEXT("Rifle.Damage"));
		TestTrue(TEXT("Undo restores 12"), Undone.HasValue() && FMath::IsNearlyEqual(Undone.GetValue(), 12.0, 1.0e-4));
	}

	TValueOrError<double, FString> Final = LyraTuner::ReadStat(TEXT("Rifle.Damage"));
	TestTrue(TEXT("Rifle damage back to 12"), Final.HasValue() && FMath::IsNearlyEqual(Final.GetValue(), 12.0, 1.0e-4));
	return true;
}

#endif

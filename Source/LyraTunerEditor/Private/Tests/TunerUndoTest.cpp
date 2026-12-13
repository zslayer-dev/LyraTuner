#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerUndoTest, "LyraTuner.Undo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

/**
 * 메모리 쓰기(WriteStatInMemory)가 에디터 Undo/Redo(Ctrl+Z/Ctrl+Y)로 되돌려지는지 확인한다.
 * 저장은 하지 않으며, 끝나면 값·BP 상태·dirty 플래그를 복원한다.
 */
bool FTunerUndoTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("GEditor"), GEditor))
	{
		return false;
	}

	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));
	FScopedStatRestore Restore(RifleId);
	if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()) ||
		!TestNotNull(TEXT("Rifle Blueprint"), Restore.GetBlueprint()))
	{
		return false;
	}
	const double Original = Restore.GetOriginalValue();

	// CDO가 트랜잭션 대상인지 기록(Modify가 Undo 버퍼에 남는 조건).
	const UObject* CDO = Restore.GetBlueprint()->GeneratedClass ? Restore.GetBlueprint()->GeneratedClass->GetDefaultObject() : nullptr;
	AddInfo(FString::Printf(TEXT("CDO RF_Transactional = %s"),
		(CDO && CDO->HasAnyFlags(RF_Transactional)) ? TEXT("true") : TEXT("false")));

	const double NewValue = 0.7;
	TValueOrError<void, FString> Write = LyraTuner::WriteStatInMemory(RifleId, NewValue);
	if (Write.HasError())
	{
		AddError(Write.GetError());
		return false;
	}

	auto ReadNow = [&RifleId]() -> double
	{
		TValueOrError<double, FString> Value = LyraTuner::ReadStat(RifleId);
		return Value.HasError() ? -1.0 : Value.GetValue();
	};

	TestEqual(TEXT("Written"), ReadNow(), NewValue, 1e-4);

	TestTrue(TEXT("UndoTransaction succeeded"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores original"), ReadNow(), Original, 1e-6);

	TestTrue(TEXT("RedoTransaction succeeded"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo reapplies new value"), ReadNow(), NewValue, 1e-4);

	return true;
}

#endif

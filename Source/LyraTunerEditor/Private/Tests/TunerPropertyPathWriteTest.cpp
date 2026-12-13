#include "Misc/AutomationTest.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPropertyPathWriteTest, "LyraTuner.Accessor.PropertyPathWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

/** 에디터 메모리의 라이플 BP 값을 바꿨다가 되돌린다. 저장·체크아웃은 하지 않는다. */
bool FTunerPropertyPathWriteTest::RunTest(const FString& Parameters)
{
	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));
	FScopedStatRestore Restore(RifleId);
	if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()) ||
		!TestNotNull(TEXT("Rifle Blueprint"), Restore.GetBlueprint()))
	{
		return false;
	}

	// 쓰기 → 다시 읽기.
	const double NewValue = 0.7;
	TValueOrError<void, FString> Write = LyraTuner::WriteStatInMemory(RifleId, NewValue);
	if (Write.HasError())
	{
		AddError(Write.GetError());
		return false;
	}
	TValueOrError<double, FString> After = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Read after write"), !After.HasError() && FMath::IsNearlyEqual(After.GetValue(), NewValue, 1e-4));
	TestTrue(TEXT("Package marked dirty"), Restore.GetBlueprint()->GetPackage()->IsDirty());

	// 범위 밖 값은 거부되고 값은 그대로.
	TestTrue(TEXT("Out of range rejected"), LyraTuner::WriteStatInMemory(RifleId, 1.5).HasError());
	TestTrue(TEXT("NaN rejected"), LyraTuner::WriteStatInMemory(RifleId, std::numeric_limits<double>::quiet_NaN()).HasError());
	TValueOrError<double, FString> Unchanged = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Value unchanged after rejects"), !Unchanged.HasError() && FMath::IsNearlyEqual(Unchanged.GetValue(), NewValue, 1e-4));

	return true;
}

#endif

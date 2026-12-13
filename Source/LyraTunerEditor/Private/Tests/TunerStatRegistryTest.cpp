#include "Misc/AutomationTest.h"
#include "TunerStatRegistry.h"
#include "TunerStatAccessor.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerStatRegistryTest, "LyraTuner.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerStatRegistryTest::RunTest(const FString& Parameters)
{
	const FTunerStatDesc* Rifle = FTunerStatRegistry::Find(TEXT("Rifle.AimingSpreadMultiplier"));
	if (!TestNotNull(TEXT("Rifle aiming stat exists"), Rifle))
	{
		return false;
	}

	TestTrue(TEXT("Min < Max"), Rifle->Min < Rifle->Max);
	TestFalse(TEXT("ObjectPath set"), Rifle->ObjectPath.IsEmpty());
	TestFalse(TEXT("PropertyPath set"), Rifle->PropertyPath.IsEmpty());
	TestTrue(TEXT("Current value 0.65 in range"), Rifle->IsInRange(0.65));
	TestTrue(TEXT("Min inclusive"), Rifle->IsInRange(Rifle->Min));
	TestTrue(TEXT("Max inclusive"), Rifle->IsInRange(Rifle->Max));
	TestFalse(TEXT("Below Min rejected"), Rifle->IsInRange(Rifle->Min - 0.01));
	TestFalse(TEXT("Above Max rejected"), Rifle->IsInRange(Rifle->Max + 0.01));

	TestNull(TEXT("Unknown stat"), FTunerStatRegistry::Find(TEXT("No.Such.Stat")));
	TestFalse(TEXT("Unknown accessor"), FTunerStatRegistry::FindAccessor(TEXT("NoSuchAccessor")).IsValid());

	return true;
}

#endif

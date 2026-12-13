#include "Misc/AutomationTest.h"
#include "TunerStatAccessor.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPropertyPathAccessorTest, "LyraTuner.Accessor.PropertyPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPropertyPathAccessorTest::RunTest(const FString& Parameters)
{
	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));

	// 레지스트리 경유 읽기: 라이플 기본값은 0.65 (에디터에서 MCP로 읽어 확인한 값).
	TValueOrError<double, FString> Read = LyraTuner::ReadStat(RifleId);
	if (!TestFalse(TEXT("ReadStat succeeds"), Read.HasError()))
	{
		AddInfo(Read.GetError());
		return false;
	}
	TestEqual(TEXT("Rifle aiming multiplier"), Read.GetValue(), 0.65, 1e-4);

	TestTrue(TEXT("Unknown stat fails"), LyraTuner::ReadStat(TEXT("No.Such.Stat")).HasError());

	// 접근기 직접 호출: 잘못된 경로는 오류.
	const TSharedPtr<ITunerStatAccessor> Accessor = FTunerStatRegistry::FindAccessor(TEXT("PropertyPath"));
	if (!TestTrue(TEXT("PropertyPath accessor registered"), Accessor.IsValid()))
	{
		return false;
	}

	FTunerStatDesc Bad = *FTunerStatRegistry::Find(RifleId);
	Bad.PropertyPath = TEXT("NoSuchProperty");
	TestTrue(TEXT("Missing property fails"), Accessor->Read(Bad).HasError());

	Bad = *FTunerStatRegistry::Find(RifleId);
	Bad.ObjectPath = TEXT("/Game/NoSuch/Asset.Asset_C");
	TestTrue(TEXT("Missing object fails"), Accessor->Read(Bad).HasError());

	// 범위 검사 (0.3~1.0).
	const FTunerStatDesc& Desc = *FTunerStatRegistry::Find(RifleId);
	TestFalse(TEXT("0.65 ok"), LyraTuner::CheckValue(Desc, 0.65).HasError());
	TestFalse(TEXT("Min ok"), LyraTuner::CheckValue(Desc, Desc.Min).HasError());
	TestFalse(TEXT("Max ok"), LyraTuner::CheckValue(Desc, Desc.Max).HasError());
	TestTrue(TEXT("Below min rejected"), LyraTuner::CheckValue(Desc, 0.29).HasError());
	TestTrue(TEXT("Above max rejected"), LyraTuner::CheckValue(Desc, 1.01).HasError());
	TestTrue(TEXT("NaN rejected"), LyraTuner::CheckValue(Desc, std::numeric_limits<double>::quiet_NaN()).HasError());

	return true;
}

#endif

#include "Misc/AutomationTest.h"
#include "TunerPIEDriver.h"

#if WITH_DEV_AUTOMATION_TESTS

// PIE 검증 실행 조건: 무기 Id → 아이템 경로·고정 60fps, 잘못된 입력 거부, 실행 전 상태. PIE를 띄우지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIERunSpecTest, "LyraTuner.PIE.RunSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIERunSpecTest::RunTest(const FString& Parameters)
{
	TValueOrError<FTunerPIERunSpec, FString> Rifle = LyraTuner::PIE::MakeRunSpec(TEXT("Rifle"), 10, true);
	if (TestFalse(TEXT("Rifle spec"), Rifle.HasError()))
	{
		const FTunerPIERunSpec& S = Rifle.GetValue();
		TestEqual(TEXT("Map"), S.MapPath, FString(TEXT("/LyraTuner/Maps/L_LyraTunerRange")));
		TestEqual(TEXT("Item"), S.ItemDefPath, FString(TEXT("/ShooterCore/Weapons/Rifle/ID_Rifle.ID_Rifle_C")));
		TestEqual(TEXT("Shots"), S.ShotCount, 10);
		TestTrue(TEXT("Aim"), S.bAim);
		TestEqual(TEXT("Fixed 60fps"), S.FixedFps, 60.0);
		TestNotNull(TEXT("Rifle item class loads"), LoadObject<UClass>(nullptr, *S.ItemDefPath));
	}

	TValueOrError<FTunerPIERunSpec, FString> Pistol = LyraTuner::PIE::MakeRunSpec(TEXT("Pistol"), 3, false);
	if (TestFalse(TEXT("Pistol spec"), Pistol.HasError()))
	{
		TestNotNull(TEXT("Pistol item class loads"), LoadObject<UClass>(nullptr, *Pistol.GetValue().ItemDefPath));
		TestFalse(TEXT("Pistol no aim"), Pistol.GetValue().bAim);
	}

	TestTrue(TEXT("Unknown weapon rejected"), LyraTuner::PIE::MakeRunSpec(TEXT("Rocket"), 10, true).HasError());
	TestTrue(TEXT("0 shots rejected"), LyraTuner::PIE::MakeRunSpec(TEXT("Rifle"), 0, true).HasError());
	TestTrue(TEXT("61 shots rejected"), LyraTuner::PIE::MakeRunSpec(TEXT("Rifle"), 61, true).HasError());

	// PIE 인스턴스 덮어쓰기: 시뮬레이터 입력 프로퍼티만, 값 0~100.
	auto One = [](const TCHAR* Key, double Value)
	{
		TMap<FString, double> M;
		M.Add(Key, Value);
		return M;
	};
	TestFalse(TEXT("No overrides ok"), LyraTuner::PIE::ValidateInstanceOverrides(TMap<FString, double>()).HasError());
	TestFalse(TEXT("Delay override ok"), LyraTuner::PIE::ValidateInstanceOverrides(One(TEXT("SpreadRecoveryCooldownDelay"), 1.0)).HasError());
	TestTrue(TEXT("Unknown property rejected"), LyraTuner::PIE::ValidateInstanceOverrides(One(TEXT("Bogus"), 1.0)).HasError());
	TestTrue(TEXT("Negative rejected"), LyraTuner::PIE::ValidateInstanceOverrides(One(TEXT("SpreadRecoveryCooldownDelay"), -1.0)).HasError());

	// 측정 격리: 탄퍼짐 실행은 반동·점사 끔, 반동 비교는 탄퍼짐만 끔, 처치 확인은 둘 다 끔.
	auto SpreadOff = [](const FTunerPIERunSpec& S)
	{
		const double* Aim = S.InstanceOverrides.Find(TEXT("SpreadAngleMultiplier_Aiming"));
		const double* Still = S.InstanceOverrides.Find(TEXT("SpreadAngleMultiplier_StandingStill"));
		return Aim && Still && *Aim == 0.0 && *Still == 0.0;
	};
	if (Rifle.HasValue())
	{
		TestTrue(TEXT("Spread run: combat off"), Rifle.GetValue().bDisableCombat);
		TestFalse(TEXT("Spread run: spread on"), SpreadOff(Rifle.GetValue()));
		TestTrue(TEXT("Window size set (quiet screen)"), Rifle.GetValue().WindowSize == FIntPoint(1600, 900));
	}
	const TValueOrError<FTunerPIERunSpec, FString> SpreadCmp = LyraTuner::PIE::MakeComparisonRunSpec(TEXT("Rifle"), 10, true, NAME_None);
	if (TestFalse(TEXT("Spread comparison spec"), SpreadCmp.HasError()))
	{
		TestTrue(TEXT("Spread comparison: combat off"), SpreadCmp.GetValue().bDisableCombat);
		TestFalse(TEXT("Spread comparison: spread on"), SpreadOff(SpreadCmp.GetValue()));
	}
	const TValueOrError<FTunerPIERunSpec, FString> RecoilCmp = LyraTuner::PIE::MakeComparisonRunSpec(TEXT("Rifle"), 10, true, TEXT("Rifle.RecoilVerticalKick"));
	if (TestFalse(TEXT("Recoil comparison spec"), RecoilCmp.HasError()))
	{
		TestFalse(TEXT("Recoil comparison: combat on"), RecoilCmp.GetValue().bDisableCombat);
		TestTrue(TEXT("Recoil comparison: spread off"), SpreadOff(RecoilCmp.GetValue()));
		TestFalse(TEXT("Spread-off overrides are valid"), LyraTuner::PIE::ValidateInstanceOverrides(RecoilCmp.GetValue().InstanceOverrides).HasError());
	}
	const TValueOrError<FTunerPIERunSpec, FString> Kill = LyraTuner::PIE::MakeKillCheckRunSpec(TEXT("Rifle"), 5.0, false);
	if (TestFalse(TEXT("Kill check spec"), Kill.HasError()))
	{
		TestTrue(TEXT("Kill check: combat off"), Kill.GetValue().bDisableCombat);
		TestTrue(TEXT("Kill check: spread off"), SpreadOff(Kill.GetValue()));
	}

	// delay 확인: 잘못된 입력은 PIE를 띄우기 전에 거부한다.
	TestTrue(TEXT("Delay check bad weapon"), LyraTuner::PIE::StartDelayCheck(TEXT("Rocket"), 15, 1.0).HasError());
	TestTrue(TEXT("Delay check delay out of range"), LyraTuner::PIE::StartDelayCheck(TEXT("Rifle"), 15, 6.0).HasError());
	TestTrue(TEXT("Delay check same as asset (0.15)"), LyraTuner::PIE::StartDelayCheck(TEXT("Rifle"), 15, 0.15).HasError());
	return true;
}

#endif

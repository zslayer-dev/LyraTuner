#include "Accessors/TunerPropertyPathAccessor.h"
#include "Misc/AutomationTest.h"
#include "TunerPIEDriver.h"
#include "TunerPIELive.h"
#include "TunerPIELog.h"
#include "TunerReflection.h"
#include "TunerStatDesc.h"
#include "TunerStatRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerPIEVolleyTestDetail
{
	/** 연사 2회 합성 기록: 연사마다 3발(프레임 100·109·118 / 400·409·418), 탄착 2·3개. */
	FTunerPIESpreadLog MakeTwoVolleyLog()
	{
		FTunerPIESpreadLog Log;
		Log.WeaponClass = TEXT("B_WeaponInstance_Rifle_C");
		Log.MinSpreadAngle = 2.5;
		Log.FireStartFrame = 100;
		Log.VolleyStartFrames = { 100, 400 };
		for (const int64 Base : { 100, 400 })
		{
			for (int32 i = 0; i < 3; ++i)
			{
				FTunerPIEShot& S = Log.Shots.AddDefaulted_GetRef();
				S.State.Frame = Base + 9 * i;
				S.State.WorldTime = Base / 60.0 + 0.15 * i;
				S.bIsFire = true;
				S.Ability = TEXT("GA_Weapon_Fire_Rifle_Auto_C");
				FTunerPIEFrame& F = Log.Frames.AddDefaulted_GetRef();
				F.Frame = S.State.Frame;
			}
		}
		auto AddImpact = [&Log](int64 Frame, int32 Volley, double Offset)
		{
			FTunerPIEImpact& I = Log.Impacts.AddDefaulted_GetRef();
			I.Frame = Frame;
			I.Volley = Volley;
			I.OffsetDeg = Offset;
		};
		AddImpact(101, 1, 1.0);
		AddImpact(110, 1, 3.0);
		AddImpact(401, 2, 0.5);
		AddImpact(410, 2, 1.0);
		AddImpact(419, 2, 1.5);
		return Log;
	}
}

// 연사별 기록 자르기, 탄착 각도·통계, 비교 실행 조건, PIE 즉시 반영(PIE가 아닐 때 동작)과 인스턴스 쓰기 보호. PIE를 띄우지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIEVolleyTest, "LyraTuner.PIE.Volley",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIEVolleyTest::RunTest(const FString& Parameters)
{
	using namespace TunerPIEVolleyTestDetail;
	using namespace LyraTuner::PIE;

	const FTunerPIESpreadLog Log = MakeTwoVolleyLog();
	const FTunerPIESpreadLog V1 = SliceVolley(Log, 0);
	const FTunerPIESpreadLog V2 = SliceVolley(Log, 1);
	TestEqual(TEXT("V1 shots"), V1.Shots.Num(), 3);
	TestEqual(TEXT("V2 shots"), V2.Shots.Num(), 3);
	TestEqual(TEXT("V2 fire start"), V2.FireStartFrame, int64(400));
	TestEqual(TEXT("V2 first shot frame"), V2.Shots[0].State.Frame, int64(400));
	TestEqual(TEXT("V1 impacts"), V1.Impacts.Num(), 2);
	TestEqual(TEXT("V2 impacts"), V2.Impacts.Num(), 3);
	TestEqual(TEXT("V2 counted shots"), CountFireShots(V2), 3);
	TestEqual(TEXT("Out of range slice = original"), SliceVolley(Log, 5).Shots.Num(), 6);

	const TArray<FTunerPIEVolleyImpacts> Stats = SummarizeImpacts(Log);
	if (TestEqual(TEXT("Two volleys"), Stats.Num(), 2))
	{
		TestEqual(TEXT("V1 mean"), Stats[0].MeanOffsetDeg, 2.0, 1.0e-9);
		TestEqual(TEXT("V1 max"), Stats[0].MaxOffsetDeg, 3.0, 1.0e-9);
		TestEqual(TEXT("V2 count"), Stats[1].ImpactCount, 3);
		TestEqual(TEXT("V2 mean"), Stats[1].MeanOffsetDeg, 1.0, 1.0e-9);
	}

	// 10m 앞에서 옆으로 tan(1°)×10m 떨어진 점 = 1°.
	const double Off = ImpactOffsetDeg(FVector::ZeroVector, FVector::ForwardVector, FVector(1000.0, 1000.0 * FMath::Tan(FMath::DegreesToRadians(1.0)), 0.0));
	TestEqual(TEXT("Offset 1 deg"), Off, 1.0, 1.0e-6);
	TestEqual(TEXT("Zero dir"), ImpactOffsetDeg(FVector::ZeroVector, FVector::ZeroVector, FVector(1, 0, 0)), -1.0);

	// 비교 실행 조건.
	TValueOrError<FTunerPIERunSpec, FString> Cmp = MakeComparisonRunSpec(TEXT("Rifle"), 30, false, TEXT("Rifle.StandingStillSpreadMultiplier"));
	if (TestFalse(TEXT("Comparison spec"), Cmp.HasError()))
	{
		const FTunerPIERunSpec& S = Cmp.GetValue();
		TestEqual(TEXT("2 volleys"), S.VolleyCount, 2);
		TestTrue(TEXT("Hold"), S.bHoldBetweenVolleys);
		TestTrue(TEXT("Mark impacts"), S.bMarkImpacts);
		TestTrue(TEXT("Window 1600x900"), S.WindowSize == FIntPoint(1600, 900));
	}
	TestTrue(TEXT("Other weapon's stat rejected"), MakeComparisonRunSpec(TEXT("Rifle"), 30, false, TEXT("Pistol.AimingSpreadMultiplier")).HasError());
	TestTrue(TEXT("Other weapon's recoil stat rejected"), MakeComparisonRunSpec(TEXT("Rifle"), 30, false, TEXT("Pistol.RecoilVerticalKick")).HasError());
	TestTrue(TEXT("Damage stat rejected (not property path on weapon)"), MakeComparisonRunSpec(TEXT("Rifle"), 30, false, TEXT("Rifle.MagazineSize")).HasError());
	TestTrue(TEXT("Continue without run"), ContinueSpreadRun().HasError());

	// PIE 즉시 반영: PIE가 아니면 아무것도 하지 않는다. 에셋(CDO)에는 인스턴스 쓰기를 거부한다.
	if (const FTunerStatDesc* Desc = FTunerStatRegistry::Find(TEXT("Rifle.AimingSpreadMultiplier")); TestNotNull(TEXT("Rifle aiming desc"), Desc))
	{
		TestEqual(TEXT("No PIE instances"), FindPIEInstances(*Desc).Num(), 0);
		const TValueOrError<int32, FString> Pushed = PushToPIEInstances(*Desc, 0.5);
		TestTrue(TEXT("No PIE: pushed 0"), Pushed.HasValue() && Pushed.GetValue() == 0);

		TValueOrError<UObject*, FString> Cdo = LyraTuner::Reflection::LoadTargetObject(Desc->ObjectPath);
		if (TestTrue(TEXT("CDO loads"), Cdo.HasValue()))
		{
			const TValueOrError<double, FString> Read = ReadStatOnObject(Cdo.GetValue(), *Desc);
			TestTrue(TEXT("Read CDO 0.65"), Read.HasValue() && FMath::IsNearlyEqual(Read.GetValue(), 0.65, 1.0e-5));
			TestTrue(TEXT("Instance write refuses CDO"), FTunerPropertyPathAccessor::WriteOnObject(Cdo.GetValue(), Desc->PropertyPath, 0.5).HasError());
			const TValueOrError<double, FString> After = ReadStatOnObject(Cdo.GetValue(), *Desc);
			TestTrue(TEXT("CDO unchanged"), After.HasValue() && FMath::IsNearlyEqual(After.GetValue(), 0.65, 1.0e-5));
		}
	}
	if (const FTunerStatDesc* Damage = FTunerStatRegistry::Find(TEXT("Rifle.Damage")); TestNotNull(TEXT("Damage desc"), Damage))
	{
		// PIE가 아니면 대상 여부와 상관없이 0을 돌려준다(PIE 중이면 거부).
		TestTrue(TEXT("Damage no PIE"), PushToPIEInstances(*Damage, 12.0).HasValue());
	}
	return true;
}

#endif

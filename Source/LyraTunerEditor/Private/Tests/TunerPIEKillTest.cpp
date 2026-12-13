#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TunerDamageModel.h"
#include "TunerPIEDriver.h"
#include "TunerPIEKill.h"
#include "TunerPIELog.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerPIEKillTestDetail
{
	/** 최대 체력 100 표적에 Damage씩 Count번 명중한 기록(체력은 0에서 잘림). */
	void AddHits(TArray<FTunerPIEDamageHit>& Hits, int32 Volley, int64 FirstFrame, double Damage, int32 Count, double MaxHealth = 100.0)
	{
		double Health = MaxHealth;
		for (int32 i = 0; i < Count; ++i)
		{
			FTunerPIEDamageHit& H = Hits.AddDefaulted_GetRef();
			H.Frame = FirstFrame + 9 * i;
			H.Volley = Volley;
			H.HealthBefore = Health;
			Health = FMath::Max(0.0, Health - Damage);
			H.HealthAfter = Health;
			H.MaxHealth = MaxHealth;
		}
	}

	FTunerKillResult Predict(double BaseDamage)
	{
		FTunerDamageParams Params;
		Params.BaseDamage = BaseDamage;
		FTunerKillScenario Scenario;
		Scenario.DistanceMeters = 6.0;
		return LyraTuner::Damage::ComputeShotsToKill(Params, Scenario);
	}
}

// 처치 실측 판정(연사별 명중 수·1회 데미지·최대 체력, 마지막 명중 잘림, 약점 명중 감지), CSV D 줄, 처치 확인 실행 조건. PIE를 띄우지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPIEKillTest, "LyraTuner.PIE.KillCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPIEKillTest::RunTest(const FString& Parameters)
{
	using namespace TunerPIEKillTestDetail;
	using namespace LyraTuner::PIE;

	// 데미지 12 → 9발(12×8 = 96), 20 → 5발. 1차 12로 9명중, 2차 20으로 5명중(다음 발 반영 시나리오).
	const FTunerKillResult P12 = Predict(12.0);
	const FTunerKillResult P20 = Predict(20.0);
	TestEqual(TEXT("Predict 12 -> 9"), P12.ShotsToKill, 9);
	TestEqual(TEXT("Predict 20 -> 5"), P20.ShotsToKill, 5);

	TArray<FTunerPIEDamageHit> Hits;
	AddHits(Hits, 1, 100, 12.0, 9);
	AddHits(Hits, 2, 900, 20.0, 5);
	// 처치 뒤 시신 명중은 세지 않는다.
	FTunerPIEDamageHit& After = Hits.AddDefaulted_GetRef();
	After.Frame = 200;
	After.Volley = 1;
	After.MaxHealth = 100.0;

	const FTunerPIEKillVolley V1 = EvaluateKillVolley(Hits, 1, 11, P12, 100.0);
	TestTrue(TEXT("V1 pass"), V1.bPass);
	TestEqual(TEXT("V1 hits to kill"), V1.HitsToKill, 9);
	TestEqual(TEXT("V1 hit count (after kill ignored)"), V1.HitCount, 9);
	TestEqual(TEXT("V1 damage"), V1.MeasuredDamage, 12.0, 1.0e-9);
	TestEqual(TEXT("V1 shots"), V1.ShotsFired, 11);
	TestEqual(TEXT("V1 max health"), V1.MaxHealth, 100.0, 1.0e-9);

	const FTunerPIEKillVolley V2 = EvaluateKillVolley(Hits, 2, 5, P20, 100.0);
	TestTrue(TEXT("V2 pass"), V2.bPass);
	TestEqual(TEXT("V2 hits to kill"), V2.HitsToKill, 5);

	// 2차를 이전 값(12)으로 예측하면 실패: 다음 발에 반영됐다는 뜻.
	const FTunerPIEKillVolley V2Old = EvaluateKillVolley(Hits, 2, 5, P12, 100.0);
	TestFalse(TEXT("V2 vs old damage fails"), V2Old.bPass);
	TestEqual(TEXT("V2 vs old: unexpected hits"), V2Old.UnexpectedHits, 5);

	// 약점 명중(18 = 12×1.5)이 섞이면 예상 밖 명중으로 실패.
	TArray<FTunerPIEDamageHit> Weak;
	AddHits(Weak, 1, 100, 12.0, 2);
	FTunerPIEDamageHit& W = Weak.AddDefaulted_GetRef();
	W.Volley = 1;
	W.HealthBefore = 76.0;
	W.HealthAfter = 58.0;
	W.MaxHealth = 100.0;
	const FTunerPIEKillVolley VW = EvaluateKillVolley(Weak, 1, 3, P12, 100.0);
	TestFalse(TEXT("Weak spot: fail"), VW.bPass);
	TestFalse(TEXT("Weak spot: not killed"), VW.bKilled);
	TestEqual(TEXT("Weak spot: unexpected 1"), VW.UnexpectedHits, 1);

	// 최대 체력이 전제와 다르면 실패.
	TArray<FTunerPIEDamageHit> Tough;
	AddHits(Tough, 1, 100, 12.0, 13, 150.0);
	const FTunerPIEKillVolley VT = EvaluateKillVolley(Tough, 1, 13, P12, 100.0);
	TestFalse(TEXT("Max health 150: fail"), VT.bPass);
	TestTrue(TEXT("Killed"), VT.bKilled);

	TestFalse(TEXT("No hits: fail"), EvaluateKillVolley(Hits, 3, 30, P12, 100.0).bPass);
	TestTrue(TEXT("Markdown has PASS"), FormatKillMarkdown({ V1, V2 }).Contains(TEXT("| 1 | 11 | 9 | 100.00 | 12.00 | 12.00 | 9 | 9 | PASS")));

	// CSV D 줄: Final 열 = 감소량, Pitch·Yaw 빈칸(v0.7 S4), Note = "v<연사> 이전 이후 최대".
	FTunerPIESpreadLog Log;
	Log.DamageHits = { Hits[8] };
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("LyraTunerKillTest.csv"));
	if (TestFalse(TEXT("WriteCsv"), WriteCsv(Log, Path).HasError()))
	{
		FString Csv;
		FFileHelper::LoadFileToString(Csv, *Path);
		TestTrue(TEXT("D row"), Csv.Contains(TEXT("D,172,,,,,,4.000000,,,v1 4.0000 0.0000 100.0000")));
	}

	// 실행 조건.
	TValueOrError<FTunerPIERunSpec, FString> Spec = MakeKillCheckRunSpec(TEXT("Rifle"), 6.0, true);
	if (TestFalse(TEXT("Kill spec"), Spec.HasError()))
	{
		const FTunerPIERunSpec& S = Spec.GetValue();
		TestTrue(TEXT("Kill check"), S.bKillCheck);
		TestTrue(TEXT("Aim"), S.bAim);
		TestEqual(TEXT("2 volleys"), S.VolleyCount, 2);
		TestTrue(TEXT("Hold"), S.bHoldBetweenVolleys);
		TestEqual(TEXT("Distance"), S.TargetDistanceMeters, 6.0);
	}
	TValueOrError<FTunerPIERunSpec, FString> One = MakeKillCheckRunSpec(TEXT("Pistol"), 4.0, false);
	if (TestFalse(TEXT("Pistol spec"), One.HasError()))
	{
		TestEqual(TEXT("1 volley"), One.GetValue().VolleyCount, 1);
		TestTrue(TEXT("Pistol tap fire"), One.GetValue().bTapFire);
	}
	TestTrue(TEXT("Too far"), MakeKillCheckRunSpec(TEXT("Rifle"), 12.0, false).HasError());
	TestTrue(TEXT("Unknown weapon"), MakeKillCheckRunSpec(TEXT("Shotgun"), 6.0, false).HasError());
	return true;
}

#endif

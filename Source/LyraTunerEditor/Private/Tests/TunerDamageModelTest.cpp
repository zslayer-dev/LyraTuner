#include "Misc/AutomationTest.h"
#include "TunerChangeOps.h"
#include "TunerDamageModel.h"
#include "TunerStatOps.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	FTunerKillScenario MakeKill(double Meters, bool bWeakSpot)
	{
		FTunerKillScenario S;
		S.TargetHealth = 100.0;
		S.DistanceMeters = Meters;
		S.bWeakSpot = bWeakSpot;
		return S;
	}
}

// 실제 라이플·권총 값으로 처치 발 수(체력 100). 손계산: 라이플 12 → 20m 몸통 9, 약점 18 → 6, 30m(감쇠 0.5) 몸통 6 → 17, 약점 9 → 12.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerShotsToKillTest, "LyraTuner.Damage.ShotsToKill",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerShotsToKillTest::RunTest(const FString& Parameters)
{
	TValueOrError<FTunerDamageParams, FString> Rifle = LyraTuner::Damage::ReadDamageParams(TEXT("Rifle"));
	if (Rifle.HasError())
	{
		AddError(Rifle.GetError());
		return false;
	}
	const FTunerDamageParams& R = Rifle.GetValue();
	TestEqual(TEXT("Rifle base damage"), R.BaseDamage, 12.0, 1.0e-4);
	TestEqual(TEXT("Rifle weak spot 1.5"), R.WeakSpotMultiplier, 1.5, 1.0e-4);

	auto Shots = [&R](double Meters, bool bWeak) { return LyraTuner::Damage::ComputeShotsToKill(R, MakeKill(Meters, bWeak)); };
	TestEqual(TEXT("Rifle 20m body"), Shots(20.0, false).ShotsToKill, 9);
	TestEqual(TEXT("Rifle 20m weak"), Shots(20.0, true).ShotsToKill, 6);
	TestEqual(TEXT("Rifle 28m body (falloff edge)"), Shots(28.0, false).ShotsToKill, 9);
	TestEqual(TEXT("Rifle 30m body"), Shots(30.0, false).ShotsToKill, 17);
	TestEqual(TEXT("Rifle 30m weak"), Shots(30.0, true).ShotsToKill, 12);
	TestEqual(TEXT("Rifle 30m attenuation"), Shots(30.0, false).DistanceAttenuation, 0.5, 1.0e-6);
	TestEqual(TEXT("Rifle 20m weak damage"), Shots(20.0, true).DamagePerShot, 18.0, 1.0e-4);

	// 합성: 데미지 0이면 처치 불가.
	FTunerDamageParams Zero = R;
	Zero.BaseDamage = 0.0;
	TestEqual(TEXT("Zero damage never kills"), LyraTuner::Damage::ComputeShotsToKill(Zero, MakeKill(10.0, false)).ShotsToKill, -1);

	TValueOrError<FTunerDamageParams, FString> Pistol = LyraTuner::Damage::ReadDamageParams(TEXT("Pistol"));
	if (TestFalse(TEXT("Pistol params"), Pistol.HasError()))
	{
		TestEqual(TEXT("Pistol base damage"), Pistol.GetValue().BaseDamage, 18.0, 1.0e-4);
		const FTunerKillResult P10 = LyraTuner::Damage::ComputeShotsToKill(Pistol.GetValue(), MakeKill(10.0, false));
		AddInfo(FString::Printf(TEXT("Pistol 10m body: atten %.2f, %d shots, weak x%.2f"),
			P10.DistanceAttenuation, P10.ShotsToKill, Pistol.GetValue().WeakSpotMultiplier));
		TestEqual(TEXT("Pistol 10m body"), P10.ShotsToKill, 6);
	}
	else
	{
		AddError(Pistol.GetError());
	}

	TValueOrError<FTunerKillReport, FString> Report = LyraTuner::Damage::GetShotsToKill(TEXT("Rifle"), MakeKill(20.0, false));
	if (TestFalse(TEXT("Report"), Report.HasError()))
	{
		const FString& Md = Report.GetValue().Markdown;
		AddInfo(Md);
		TestTrue(TEXT("Report result"), Md.Contains(TEXT("**9발**")));
		TestTrue(TEXT("Report grid 20m bold"), Md.Contains(TEXT("| **20m** | **9발** | **6발** |")));
		TestTrue(TEXT("Report grid 30m"), Md.Contains(TEXT("| 30m | 17발 | 12발 |")));
	}
	TestTrue(TEXT("Unknown weapon rejected"), LyraTuner::Damage::GetShotsToKill(TEXT("Rocket"), MakeKill(20.0, false)).HasError());
	return true;
}

// 목표 처치 발 수 → 데미지 후보 → 변경안. 에셋 값은 그대로(변경안은 거부 처리).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDamageSuggestTest, "LyraTuner.Damage.Suggest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerDamageSuggestTest::RunTest(const FString& Parameters)
{
	const FName StatId(TEXT("Rifle.Damage"));
	auto Suggest = [this, StatId](int32 Target) -> TOptional<FTunerDamageSuggestion>
	{
		TValueOrError<FTunerDamageSuggestion, FString> R =
			LyraTuner::Damage::SuggestDamageForShotsToKill(StatId, MakeKill(20.0, false), Target, TEXT("라이플 좀 세게"));
		if (R.HasError())
		{
			AddError(R.GetError());
			return {};
		}
		if (R.GetValue().bProposed)
		{
			(void)LyraTuner::RejectChange(R.GetValue().Proposal.Id);
		}
		return R.GetValue();
	};

	// 9 → 7발: 100/7 = 14.2857 → 14.29.
	if (TOptional<FTunerDamageSuggestion> S = Suggest(7))
	{
		TestTrue(TEXT("Stronger found"), S->bFound && S->bProposed);
		TestEqual(TEXT("Stronger candidate"), S->CandidateDamage, 14.29, 1.0e-9);
		TestEqual(TEXT("Before 9"), S->Before.ShotsToKill, 9);
		TestEqual(TEXT("After 7"), S->After.ShotsToKill, 7);
		TestEqual(TEXT("Proposal new value"), S->Proposal.NewValue, 14.29, 1.0e-9);
		TestTrue(TEXT("Reason has summary"), S->Proposal.Reason.Contains(TEXT("처치 9발 → 7발")));
		TestTrue(TEXT("Markdown header"), S->Markdown.Contains(TEXT("### Rifle.Damage: 12.00 → 14.29 (제안)")));
		TestTrue(TEXT("Markdown grid 20m"), S->Markdown.Contains(TEXT("| **20m** | **9발** | **7발** | **6발** | **5발** |")));
		AddInfo(S->Markdown);
	}

	// 9 → 11발(약하게): 데미지 < 10 중 가장 큰 9.99.
	if (TOptional<FTunerDamageSuggestion> S = Suggest(11))
	{
		TestTrue(TEXT("Weaker found"), S->bFound && S->bProposed);
		TestEqual(TEXT("Weaker candidate"), S->CandidateDamage, 9.99, 1.0e-9);
		TestEqual(TEXT("After 11"), S->After.ShotsToKill, 11);
	}

	if (TOptional<FTunerDamageSuggestion> S = Suggest(9))
	{
		TestTrue(TEXT("Already satisfied"), S->bAlreadySatisfied && !S->bProposed);
	}

	// 2발: 50 필요 > 상한 30 → 도달 불가, 참고값 30.
	if (TOptional<FTunerDamageSuggestion> S = Suggest(2))
	{
		TestFalse(TEXT("Unreachable"), S->bFound || S->bProposed);
		TestEqual(TEXT("Unreachable reference"), S->CandidateDamage, 30.0, 1.0e-9);
		TestTrue(TEXT("Unreachable markdown"), S->Markdown.Contains(TEXT("(도달 불가)")));
	}

	TestTrue(TEXT("Spread stat rejected"), LyraTuner::Damage::SuggestDamageForShotsToKill(
		TEXT("Rifle.AimingSpreadMultiplier"), MakeKill(20.0, false), 7, FString()).HasError());
	TestTrue(TEXT("Zero target rejected"), LyraTuner::Damage::SuggestDamageForShotsToKill(StatId, MakeKill(20.0, false), 0, FString()).HasError());

	TValueOrError<double, FString> Now = LyraTuner::ReadStat(StatId);
	TestTrue(TEXT("Asset damage unchanged 12"), Now.HasValue() && FMath::IsNearlyEqual(Now.GetValue(), 12.0, 1.0e-4));
	return true;
}

#endif

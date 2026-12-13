#include "Misc/AutomationTest.h"
#include "Accessors/TunerCombatProfileAccessor.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "TunerChangeOps.h"
#include "TunerCombatProfile.h"
#include "TunerRecoilModel.h"
#include "TunerRecoilSim.h"
#include "TunerRecoilSimInternal.h"
#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.7 S3 반동 튜너 연결 테스트. 지표 기대값은 손계산(틱 1/60s, 발사 뒤 같은 틱 회복).
 * 순수 함수 테스트는 에셋 없이, 레지스트리·접근기 테스트는 CP_Rifle·CP_Pistol(읽기만)을 쓴다.
 */
namespace LyraTunerRecoilTunerTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr double Dt = 1.0 / 60.0;

	FTunerRecoilParams Params(float Vertical, float Horizontal, float FirstShot, float Delay, float Rate)
	{
		FTunerRecoilParams P;
		P.VerticalKickDeg = Vertical;
		P.HorizontalKickDeg = Horizontal;
		P.FirstShotScale = FirstShot;
		P.RecoveryDelay = Delay;
		P.RecoveryRateDegPerSec = Rate;
		P.PatternSeed = 7;
		return P;
	}

	FTunerRecoilTargetSpec Spec(ETunerRecoilMetric Metric, int32 ShotCount, ETunerCompare Compare, double Target)
	{
		FTunerRecoilTargetSpec S;
		S.Metric = Metric;
		S.ShotCount = ShotCount;
		S.Compare = Compare;
		S.Target = Target;
		return S;
	}

	double Metric(const FTunerRecoilSimResult& Sim, ETunerRecoilMetric Metric, int32 ShotCount)
	{
		const FTunerMetricEval Eval = LyraTuner::Recoil::EvaluateMetric(Sim, Spec(Metric, ShotCount, ETunerCompare::LessEqual, 0.0));
		return Eval.bValid ? Eval.Value : -1.0;
	}
}

// 누적 수직: (1) 간격 0.15s = 회복 지연 0.15s 경계 -> 연사 중 회복 0 -> 0.5×1.3 + 9×0.5 = 5.15
// (2) 간격 0.2s(12틱), 수평 0, 속도 4°/s -> 발 사이 회복은 10·11틱 2틱분(12틱은 발사가 먼저라 지연이 다시 시작)
//     = 4 × 2/60 = 0.1333 -> 0.65 + 9×(0.5-0.1333) = 3.95
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilAccumVerticalTest, "LyraTuner.Combat.Tuner.AccumVertical", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilAccumVerticalTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	const FTunerRecoilSimResult Boundary = Simulate(Params(0.5f, 0.2f, 1.3f, 0.15f, 10.0f), MakeShotTimes(10, 9, Dt), Dt);
	TestEqual(TEXT("10 shots"), Boundary.Shots.Num(), 10);
	TestEqual(TEXT("Boundary: no recovery while firing"), Metric(Boundary, ETunerRecoilMetric::AccumVerticalAtShot, 10), 5.15, 1e-5);
	TestEqual(TEXT("Shot 1 = first shot scale"), Metric(Boundary, ETunerRecoilMetric::AccumVerticalAtShot, 1), 0.65, 1e-5);

	const FTunerRecoilSimResult Gap = Simulate(Params(0.5f, 0.0f, 1.3f, 0.15f, 4.0f), MakeShotTimes(10, 12, Dt), Dt);
	TestEqual(TEXT("Recovery between shots"), Metric(Gap, ETunerRecoilMetric::AccumVerticalAtShot, 10), 0.65 + 9.0 * (0.5 - 4.0 * 2.0 / 60.0), 1e-4);
	TestEqual(TEXT("Shot index beyond sim -> invalid"), Metric(Gap, ETunerRecoilMetric::AccumVerticalAtShot, 11), -1.0);
	return true;
}

// 수평 흔들림 폭: 회복 없는 경계 조건에서 누적 yaw(0 포함)의 최대 - 최소를 수식 킥으로 직접 더한 값과 비교
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilSwayWidthTest, "LyraTuner.Combat.Tuner.SwayWidth", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilSwayWidthTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	const FTunerRecoilParams P = Params(0.5f, 0.2f, 1.3f, 0.15f, 10.0f);
	const FTunerRecoilSimResult Sim = Simulate(P, MakeShotTimes(10, 9, Dt), Dt);

	double Yaw = 0.0;
	double MinYaw = 0.0;
	double MaxYaw = 0.0;
	for (int32 i = 0; i < 10; ++i)
	{
		Yaw += FTunerRecoilModel::ComputeKick(P, i).Y;
		MinYaw = FMath::Min(MinYaw, Yaw);
		MaxYaw = FMath::Max(MaxYaw, Yaw);
	}
	TestTrue(TEXT("Seed 7 sways"), MaxYaw - MinYaw > 0.0);
	TestEqual(TEXT("Sway width"), Metric(Sim, ETunerRecoilMetric::HorizontalSwayWidth, 10), MaxYaw - MinYaw, 1e-9);
	TestTrue(TEXT("Width within 10 x horizontal x first shot"), MaxYaw - MinYaw <= 0.2 * (1.3 + 9) + 1e-9);

	const FTunerRecoilSimResult NoSway = Simulate(Params(0.5f, 0.0f, 1.0f, 0.15f, 10.0f), MakeShotTimes(10, 9, Dt), Dt);
	TestEqual(TEXT("No horizontal kick -> width 0"), Metric(NoSway, ETunerRecoilMetric::HorizontalSwayWidth, 10), 0.0, 1e-12);
	return true;
}

// 회복 시간: 1발 0.55°, 지연 0.15s, 10°/s -> 0.15 + 0.055 = 0.205s -> 그 이상인 첫 틱 13 -> 13/60 = 0.21667s
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilRecoveryTimeTest, "LyraTuner.Combat.Tuner.RecoveryTime", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilRecoveryTimeTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	const FTunerRecoilSimResult One = Simulate(Params(0.55f, 0.0f, 1.0f, 0.15f, 10.0f), MakeShotTimes(1, 9, Dt), Dt);
	TestEqual(TEXT("1 shot recovery"), Metric(One, ETunerRecoilMetric::RecoveryTime, 1), 13.0 / 60.0, 1e-9);

	const FTunerRecoilSimResult NoRate = Simulate(Params(0.55f, 0.0f, 1.0f, 0.15f, 0.0f), MakeShotTimes(1, 9, Dt), Dt);
	TestEqual(TEXT("Rate 0 -> never recovers"), Metric(NoRate, ETunerRecoilMetric::RecoveryTime, 1), -1.0);
	return true;
}

// 탐색: 10발 누적 수직 ≤ 3.5°. 경계 조건이라 누적 = V × 10.3 -> V ≤ 0.3398 -> 0.01 내림 0.33, 0.34는 불통과
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilSearchTest, "LyraTuner.Combat.Tuner.SearchVertical", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilSearchTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	const FTunerRecoilParams P = Params(0.45f, 0.2f, 1.3f, 0.15f, 10.0f);
	const TArray<double> Times = MakeShotTimes(10, 9, Dt);
	const FTunerRecoilTargetSpec S = Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 3.5);
	TValueOrError<FTunerRecoilSearchResult, FString> R = SearchParam(P, Times, Dt, TEXT("VerticalKickDeg"), 0.225, 1.125, S);
	if (!TestFalse(TEXT("Search ok"), R.HasError()))
	{
		return false;
	}
	const FTunerRecoilSearchResult& Res = R.GetValue();
	TestTrue(TEXT("Found"), Res.bFound && !Res.bAlreadySatisfied);
	TestEqual(TEXT("Current"), Res.CurrentValue, 0.45, 1e-6);
	TestEqual(TEXT("Before = 0.45 x 10.3"), Res.Before.Value, 4.635, 1e-5);
	TestEqual(TEXT("Candidate"), Res.CandidateValue, 0.33, 1e-9);
	TestTrue(TEXT("After passes"), Res.After.bPass && Res.After.Value <= 3.5);

	FTunerRecoilParams Next = P;
	Next.VerticalKickDeg = 0.34f;
	TestTrue(TEXT("0.34 fails (boundary within 0.01)"),
		Metric(Simulate(Next, Times, Dt), ETunerRecoilMetric::AccumVerticalAtShot, 10) > 3.5);

	TestTrue(TEXT("Unknown field rejected"), SearchParam(P, Times, Dt, TEXT("PatternSeed"), 0.0, 1.0, S).HasError());
	TestTrue(TEXT("ShotCount 0 rejected"),
		SearchParam(P, Times, Dt, TEXT("VerticalKickDeg"), 0.225, 1.125, Spec(ETunerRecoilMetric::AccumVerticalAtShot, 0, ETunerCompare::LessEqual, 3.5)).HasError());
	return true;
}

// 이미 충족: 10발 누적 ≤ 10° -> 바꿀 필요 없음, 후보 = 현재 값
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilAlreadySatisfiedTest, "LyraTuner.Combat.Tuner.AlreadySatisfied", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilAlreadySatisfiedTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	TValueOrError<FTunerRecoilSearchResult, FString> R = SearchParam(Params(0.45f, 0.2f, 1.3f, 0.15f, 10.0f), MakeShotTimes(10, 9, Dt), Dt,
		TEXT("VerticalKickDeg"), 0.225, 1.125, Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 10.0));
	if (!TestFalse(TEXT("Search ok"), R.HasError()))
	{
		return false;
	}
	TestTrue(TEXT("Already satisfied"), R.GetValue().bAlreadySatisfied && R.GetValue().bFound);
	TestEqual(TEXT("Candidate = current"), R.GetValue().CandidateValue, 0.45, 1e-6);
	TestEqual(TEXT("One evaluation"), R.GetValue().Evaluations, 1);
	return true;
}

// 실패 경로: 해 없는 목표 -> bFound false, 가장 가까운 값(하한) 보고. 실제 스탯이면 변경안 없음.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilUnreachableTest, "LyraTuner.Combat.Tuner.Unreachable", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilUnreachableTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;
	using namespace LyraTuner::RecoilInternal;

	const FTunerRecoilTargetSpec S = Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 1.0);
	TValueOrError<FTunerRecoilSearchResult, FString> R = SearchParam(Params(0.45f, 0.2f, 1.3f, 0.15f, 10.0f), MakeShotTimes(10, 9, Dt), Dt,
		TEXT("VerticalKickDeg"), 0.225, 1.125, S);
	if (!TestFalse(TEXT("Search ok"), R.HasError()))
	{
		return false;
	}
	TestFalse(TEXT("Not found"), R.GetValue().bFound);
	TestEqual(TEXT("Closest = lower bound"), R.GetValue().CandidateValue, 0.225, 1e-9);
	TestTrue(TEXT("Message says unreachable"), R.GetValue().Message.Contains(TEXT("도달할 수 없다")));

	// 실제 스탯: 안전 범위 하한(0.225)에서도 10발 누적 > 0.5° -> 해 없음, 변경안 없음
	TValueOrError<FTunerRecoilSuggestion, FString> Suggestion = LyraTuner::Recoil::SuggestForTarget(TEXT("Rifle.RecoilVerticalKick"),
		Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 0.5), TEXT("Unreachable test"));
	if (TestFalse(TEXT("Suggest ok"), Suggestion.HasError()))
	{
		TestFalse(TEXT("No solution"), Suggestion.GetValue().Search.bFound);
		TestFalse(TEXT("No proposal"), Suggestion.GetValue().bProposed);
		TestTrue(TEXT("Table says no solution"), Suggestion.GetValue().Markdown.Contains(TEXT("해 없음")));
	}
	else
	{
		AddError(Suggestion.GetError());
	}
	return true;
}

// 실패 경로: 프로필 없는 무기 -> 거부, 같은 클래스 프로필 둘 -> 거부, 하나 -> 선택
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilNoProfileTest, "LyraTuner.Combat.Tuner.NoProfile", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilNoProfileTest::RunTest(const FString& Parameters)
{
	using namespace LyraTuner::RecoilInternal;

	auto Make = [](UClass* WeaponClass)
	{
		UTunerCombatProfile* Profile = NewObject<UTunerCombatProfile>(GetTransientPackage(), NAME_None, RF_Transient);
		Profile->WeaponInstanceClass = TSoftClassPtr<UObject>(WeaponClass);
		return Profile;
	};
	const UTunerCombatProfile* ActorProfile = Make(AActor::StaticClass());
	const UTunerCombatProfile* ActorProfile2 = Make(AActor::StaticClass());
	const FString ActorPath = AActor::StaticClass()->GetPathName();
	const FString PawnPath = APawn::StaticClass()->GetPathName();

	const TArray<const UTunerCombatProfile*> None;
	const TArray<const UTunerCombatProfile*> Single = { ActorProfile };
	const TArray<const UTunerCombatProfile*> Duplicate = { ActorProfile, ActorProfile2 };
	TestTrue(TEXT("Empty list -> rejected"), SelectProfileForClass(None, ActorPath).HasError());
	TestTrue(TEXT("Other class -> rejected"), SelectProfileForClass(Single, PawnPath).HasError());
	TestTrue(TEXT("Duplicate -> rejected"), SelectProfileForClass(Duplicate, ActorPath).HasError());
	TValueOrError<const UTunerCombatProfile*, FString> One = SelectProfileForClass(Single, ActorPath);
	TestTrue(TEXT("Single -> selected"), One.HasValue() && One.GetValue() == ActorProfile);

	TestTrue(TEXT("Unknown weapon -> rejected"), LyraTuner::Recoil::FindProfileForWeapon(TEXT("NoSuchWeapon")).HasError());
	TestTrue(TEXT("Simulate unknown weapon -> rejected"), LyraTuner::Recoil::SimulateWeapon(TEXT("NoSuchWeapon"), 10, 0.0).HasError());
	return true;
}

// 실패 경로: 반동 접근기 대상이 프로필이 아니면 거부, 반동이 아닌 스탯으로 반동 탐색하면 거부
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilAccessorRejectTest, "LyraTuner.Combat.Tuner.AccessorRejects", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilAccessorRejectTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;

	FTunerStatDesc Desc;
	Desc.StatId = TEXT("Test.RecoilOnWeaponInstance");
	Desc.AccessorType = LyraTuner::Recoil::GetAccessorType();
	Desc.ObjectPath = TEXT("/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C");
	Desc.PropertyPath = TEXT("VerticalKickDeg");
	Desc.Min = 0.0;
	Desc.Max = 10.0;

	const FTunerCombatProfileAccessor Accessor;
	TValueOrError<double, FString> Read = Accessor.Read(Desc);
	TestTrue(TEXT("Weapon instance is not a profile"), Read.HasError() && Read.GetError().Contains(TEXT("not a combat profile")));
	TestTrue(TEXT("Write rejected too"), Accessor.WriteInMemory(Desc, 0.3).HasError());

	Desc.ObjectPath = TEXT("/LyraTuner/Combat/CP_NoSuchWeapon.CP_NoSuchWeapon");
	TestTrue(TEXT("Missing profile -> rejected"), Accessor.Read(Desc).HasError());

	TValueOrError<FTunerRecoilSuggestion, FString> NotRecoil = LyraTuner::Recoil::SuggestForTarget(TEXT("Rifle.Damage"),
		Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 3.5), TEXT("test"));
	TestTrue(TEXT("Non-recoil stat rejected"), NotRecoil.HasError() && NotRecoil.GetError().Contains(TEXT("not a recoil stat")));
	return true;
}

// 레지스트리: 반동 스탯 10개를 프로필에서 읽고(S2 첫 값), 범위 0.5~2.5배, 범위 밖 변경안 거부, 실제 무기 타이밍으로 탐색
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerRecoilRegistryTest, "LyraTuner.Combat.Tuner.RegistryStats", LyraTunerRecoilTunerTest::Flags)
bool FTunerRecoilRegistryTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerRecoilTunerTest;

	struct FCase { const TCHAR* StatId; double Initial; };
	const FCase Cases[] =
	{
		{ TEXT("Rifle.RecoilVerticalKick"), 0.45 }, { TEXT("Rifle.RecoilHorizontalKick"), 0.2 }, { TEXT("Rifle.RecoilFirstShotScale"), 1.3 },
		{ TEXT("Rifle.RecoilRecoveryDelay"), 0.15 }, { TEXT("Rifle.RecoilRecoveryRate"), 10.0 },
		{ TEXT("Pistol.RecoilVerticalKick"), 1.2 }, { TEXT("Pistol.RecoilHorizontalKick"), 0.3 }, { TEXT("Pistol.RecoilFirstShotScale"), 1.0 },
		{ TEXT("Pistol.RecoilRecoveryDelay"), 0.1 }, { TEXT("Pistol.RecoilRecoveryRate"), 15.0 },
	};
	for (const FCase& Case : Cases)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Case.StatId);
		if (!TestNotNull(*FString::Printf(TEXT("%s registered"), Case.StatId), Desc))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s accessor"), Case.StatId), Desc->AccessorType, LyraTuner::Recoil::GetAccessorType());
		TestEqual(*FString::Printf(TEXT("%s min"), Case.StatId), Desc->Min, Case.Initial * 0.5, 1e-9);
		TestEqual(*FString::Printf(TEXT("%s max"), Case.StatId), Desc->Max, Case.Initial * 2.5, 1e-9);
		TValueOrError<double, FString> Value = LyraTuner::ReadStat(Case.StatId);
		TestTrue(*FString::Printf(TEXT("%s = %g"), Case.StatId, Case.Initial), Value.HasValue() && FMath::IsNearlyEqual(Value.GetValue(), Case.Initial, 1e-6));
	}

	TValueOrError<FString, FString> RifleProfile = LyraTuner::Recoil::FindProfileForWeapon(TEXT("Rifle"));
	TestTrue(TEXT("Rifle profile"), RifleProfile.HasValue() && RifleProfile.GetValue() == TEXT("/LyraTuner/Combat/CP_Rifle.CP_Rifle"));

	TestTrue(TEXT("Out of range proposal rejected"), LyraTuner::ProposeChange(TEXT("Rifle.RecoilVerticalKick"), 2.0, TEXT("range test")).HasError());

	// 실제 라이플 타이밍(탄퍼짐 시뮬 발사 시각)으로 10발 누적 ≤ 3.5° 탐색. 변경안은 만들지 않는다.
	TValueOrError<FTunerRecoilSearchResult, FString> Search = LyraTuner::Recoil::SearchStatForTarget(TEXT("Rifle.RecoilVerticalKick"),
		Spec(ETunerRecoilMetric::AccumVerticalAtShot, 10, ETunerCompare::LessEqual, 3.5));
	if (TestFalse(TEXT("Rifle search ok"), Search.HasError()))
	{
		const FTunerRecoilSearchResult& R = Search.GetValue();
		TestTrue(TEXT("Rifle 3.5 found in range"), R.bFound && !R.bAlreadySatisfied && R.CandidateValue >= 0.225 && R.CandidateValue < 0.45);
		TestEqual(TEXT("Rifle 10 shots"), R.AfterSim.Shots.Num(), 10);
	}
	else
	{
		AddError(Search.GetError());
	}

	TValueOrError<FTunerRecoilReport, FString> Report = LyraTuner::Recoil::SimulateWeapon(TEXT("Pistol"), 5, 0.0);
	TestTrue(TEXT("Pistol simulate"), Report.HasValue() && Report.GetValue().Result.Shots.Num() == 5
		&& Report.GetValue().ProfilePath == TEXT("/LyraTuner/Combat/CP_Pistol.CP_Pistol"));
	return true;
}

/**
 * 수동 전용: CP_Rifle을 실제로 체크아웃·저장한다(이름이 "LyraTuner."로 시작하지 않아 일반 실행에 안 들어감).
 * 수직 킥 0.4 적용·저장 -> 되돌리는 변경안 적용·저장 -> 원래 값 확인. 정리는 되돌리는 변경안으로 하고, 남은 체크아웃은 사용자가 Revert한다.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatProfileSaveRoundTripTest, "LyraTunerManual.CombatProfileSaveRoundTrip", LyraTunerRecoilTunerTest::Flags)
bool FTunerCombatProfileSaveRoundTripTest::RunTest(const FString& Parameters)
{
	const FName StatId(TEXT("Rifle.RecoilVerticalKick"));
	TValueOrError<double, FString> Original = LyraTuner::ReadStat(StatId);
	if (!TestFalse(TEXT("Read original"), Original.HasError()))
	{
		return false;
	}

	auto ApplyAndSave = [this](const FGuid& Id, const TCHAR* Label) -> bool
	{
		TValueOrError<FTunerChangeProposal, FString> Applied = LyraTuner::ApplyChange(Id);
		if (Applied.HasError())
		{
			AddError(FString::Printf(TEXT("%s apply: %s"), Label, *Applied.GetError()));
			return false;
		}
		TValueOrError<FTunerChangeProposal, FString> Saved = LyraTuner::CheckOutAndSave(Id);
		if (Saved.HasError())
		{
			AddError(FString::Printf(TEXT("%s save: %s"), Label, *Saved.GetError()));
			return false;
		}
		TestTrue(FString::Printf(TEXT("%s is Saved"), Label), Saved.GetValue().State == ETunerProposalState::Saved);
		return true;
	};

	TValueOrError<FTunerChangeProposal, FString> Change = LyraTuner::ProposeChange(StatId, 0.4, TEXT("CombatProfileSaveRoundTrip"));
	if (Change.HasError())
	{
		AddError(Change.GetError());
		return false;
	}
	if (!ApplyAndSave(Change.GetValue().Id, TEXT("Change")))
	{
		return false;
	}
	TValueOrError<double, FString> Changed = LyraTuner::ReadStat(StatId);
	TestTrue(TEXT("Saved value 0.4"), Changed.HasValue() && FMath::IsNearlyEqual(Changed.GetValue(), 0.4, 1e-6));

	TValueOrError<FTunerChangeProposal, FString> Revert = LyraTuner::MakeRevertProposal(Change.GetValue().Id);
	if (Revert.HasError())
	{
		AddError(Revert.GetError());
		return false;
	}
	if (!ApplyAndSave(Revert.GetValue().Id, TEXT("Revert")))
	{
		return false;
	}

	TValueOrError<double, FString> Final = LyraTuner::ReadStat(StatId);
	TestTrue(TEXT("Back to original"), Final.HasValue() && FMath::IsNearlyEqual(Final.GetValue(), Original.GetValue(), 1e-6));
	return true;
}

#endif

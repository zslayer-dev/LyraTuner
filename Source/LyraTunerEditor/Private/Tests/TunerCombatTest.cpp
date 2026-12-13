#include "Misc/AutomationTest.h"
#include "Abilities/GameplayAbility.h"
#include "Abilities/GameplayAbility_Montage.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Misc/PackageName.h"
#include "TunerCombatProfile.h"
#include "TunerCombatProfileCreate.h"
#include "TunerCombatResolver.h"
#include "TunerRecoilModel.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.7 S2 반동 수식·프로필 해석 테스트. 기대값은 손계산.
 * Resolver 테스트는 Lyra 클래스 대신 엔진 클래스로 계층을 흉내 낸다:
 * 원거리 GA 기준 = UGameplayAbility_Montage, 다른 어빌리티 = UGameplayAbility, 무기 인스턴스 = AActor/APawn.
 */
namespace LyraTunerCombatTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr double Tol = 1e-6;

	FTunerRecoilParams RifleLike()
	{
		FTunerRecoilParams P;
		P.VerticalKickDeg = 0.5f;
		P.HorizontalKickDeg = 0.2f;
		P.FirstShotScale = 1.3f;
		P.RecoveryDelay = 0.15f;
		P.RecoveryRateDegPerSec = 10.0f;
		P.PatternSeed = 7;
		return P;
	}

	UTunerCombatProfile* MakeProfile(UClass* WeaponClass, float VerticalKick = 0.5f)
	{
		UTunerCombatProfile* Profile = NewObject<UTunerCombatProfile>(GetTransientPackage(), NAME_None, RF_Transient);
		Profile->WeaponInstanceClass = TSoftClassPtr<UObject>(WeaponClass);
		Profile->VerticalKickDeg = VerticalKick;
		Profile->HorizontalKickDeg = 0.2f;
		Profile->FirstShotScale = 1.0f;
		Profile->RecoveryRateDegPerSec = 10.0f;
		return Profile;
	}
}

// 킥: 첫 발 아닌 발 pitch = 수직(0.5), yaw는 ±수평(0.2) 안
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatKickTest, "LyraTuner.Combat.Recoil.Kick", LyraTunerCombatTest::Flags)
bool FTunerCombatKickTest::RunTest(const FString& Parameters)
{
	const FTunerRecoilParams P = LyraTunerCombatTest::RifleLike();
	for (int32 Index = 1; Index < 30; ++Index)
	{
		const FVector2D Kick = FTunerRecoilModel::ComputeKick(P, Index);
		TestEqual(FString::Printf(TEXT("shot %d pitch"), Index), Kick.X, 0.5, LyraTunerCombatTest::Tol);
		TestTrue(FString::Printf(TEXT("shot %d |yaw| <= 0.2"), Index), FMath::Abs(Kick.Y) <= 0.2 + LyraTunerCombatTest::Tol);
	}
	// 수평 0이면 yaw 0
	FTunerRecoilParams NoYaw = P;
	NoYaw.HorizontalKickDeg = 0.0f;
	TestEqual(TEXT("no horizontal -> yaw 0"), FTunerRecoilModel::ComputeKick(NoYaw, 3).Y, 0.0, LyraTunerCombatTest::Tol);
	return true;
}

// 첫 발 배율: 0.5×1.3 = 0.65, 3발 누적 pitch = 0.65 + 0.5 + 0.5 = 1.65
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatFirstShotTest, "LyraTuner.Combat.Recoil.FirstShotScale", LyraTunerCombatTest::Flags)
bool FTunerCombatFirstShotTest::RunTest(const FString& Parameters)
{
	const FTunerRecoilParams P = LyraTunerCombatTest::RifleLike();
	const FVector2D First = FTunerRecoilModel::ComputeKick(P, 0);
	TestEqual(TEXT("first pitch 0.65"), First.X, 0.65, 1e-5);
	TestTrue(TEXT("first |yaw| <= 0.2*1.3"), FMath::Abs(First.Y) <= 0.26 + 1e-5);

	FTunerRecoilState State;
	double YawSum = 0.0;
	for (int32 i = 0; i < 3; ++i)
	{
		YawSum += FTunerRecoilModel::ApplyShot(P, State, 0.1 * i).Y;
	}
	TestEqual(TEXT("accum pitch 1.65"), State.AccumPitch, 1.65, 1e-5);
	TestEqual(TEXT("accum yaw = sum of kicks"), State.AccumYaw, YawSum, LyraTunerCombatTest::Tol);
	TestEqual(TEXT("next shot index 3"), State.ShotIndex, 3);
	TestEqual(TEXT("last shot time 0.2"), State.LastShotTime, 0.2, LyraTunerCombatTest::Tol);
	return true;
}

// 시드 재현: 같은 시드면 같은 발은 같은 값(호출 순서 무관), 다른 시드면 패턴이 다름
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatSeedTest, "LyraTuner.Combat.Recoil.SeedRepro", LyraTunerCombatTest::Flags)
bool FTunerCombatSeedTest::RunTest(const FString& Parameters)
{
	const FTunerRecoilParams P = LyraTunerCombatTest::RifleLike();
	FTunerRecoilState A;
	TArray<FVector2D> Sequence;
	for (int32 i = 0; i < 10; ++i)
	{
		Sequence.Add(FTunerRecoilModel::ApplyShot(P, A, 0.1 * i));
	}
	// 역순으로 바로 계산해도 같음
	for (int32 i = 9; i >= 0; --i)
	{
		const FVector2D Direct = FTunerRecoilModel::ComputeKick(P, i);
		TestEqual(FString::Printf(TEXT("shot %d yaw repro"), i), Direct.Y, Sequence[i].Y, 0.0);
		TestEqual(FString::Printf(TEXT("shot %d pitch repro"), i), Direct.X, Sequence[i].X, 0.0);
	}
	FTunerRecoilParams Other = P;
	Other.PatternSeed = 8;
	int32 Differ = 0;
	for (int32 i = 0; i < 10; ++i)
	{
		Differ += FMath::Abs(FTunerRecoilModel::ComputeKick(Other, i).Y - Sequence[i].Y) > 1e-6 ? 1 : 0;
	}
	TestTrue(TEXT("other seed differs on most shots (>= 8/10)"), Differ >= 8);
	return true;
}

// 회복 지연: 수직 2, 첫 발 배율 1, 지연 0.15, 속도 10. t=0 한 발 -> 누적 2.
// t=0.1(dt 0.1): 지연 전이라 0. t=0.25(dt 0.15): 회복 구간 0.15~0.25 = 0.1s -> 1.0 되돌림, 누적 1.0
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatRecoveryDelayTest, "LyraTuner.Combat.Recoil.RecoveryDelay", LyraTunerCombatTest::Flags)
bool FTunerCombatRecoveryDelayTest::RunTest(const FString& Parameters)
{
	FTunerRecoilParams P;
	P.VerticalKickDeg = 2.0f;
	P.FirstShotScale = 1.0f;
	P.RecoveryDelay = 0.15f;
	P.RecoveryRateDegPerSec = 10.0f;
	FTunerRecoilState State;
	FTunerRecoilModel::ApplyShot(P, State, 0.0);

	const FVector2D Early = FTunerRecoilModel::Recover(P, State, 0.1, 0.1);
	TestTrue(TEXT("before delay -> no recovery"), Early.IsNearlyZero(1e-9));
	TestEqual(TEXT("accum still 2"), State.AccumPitch, 2.0, 1e-6);

	const FVector2D Partial = FTunerRecoilModel::Recover(P, State, 0.25, 0.15);
	TestEqual(TEXT("recovered pitch -1.0"), Partial.X, -1.0, 1e-5);
	TestEqual(TEXT("accum 1.0"), State.AccumPitch, 1.0, 1e-5);
	TestEqual(TEXT("still mid-spray (shot index 1)"), State.ShotIndex, 1);
	return true;
}

// 발사 프레임 순서(v0.7 S6.5): 수직 2(수평 0), 지연 0.1, 속도 15, 60fps. t=0 한 발 -> 누적 2.
// 7틱(0.1167): 회복 구간 0.1~0.1167 = 1프레임 -> 0.25 되돌림, 누적 1.75.
// 8틱(0.1333, 점사 2발째): 킥 -> 회복 순서면 그 프레임 회복 0(지연 다시 시작), 누적 3.75 = 시뮬·입력 발.
// 회복 -> 킥 순서(S6.5 전 점사 재활성화)면 0.25 더 회복해 3.5.
// 이 테스트는 모델 산술(순서에 따른 값)만 고정한다. UTunerCombatSubsystem::Tick의 실제 순서(점사 재활성화 -> 회복)는
// PIE(run_20261211_164558, BurstPistol 클라 = 시뮬 0.0000°)로만 확인했다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatShotFrameOrderTest, "LyraTuner.Combat.Recoil.ShotFrameNoRecovery", LyraTunerCombatTest::Flags)
bool FTunerCombatShotFrameOrderTest::RunTest(const FString& Parameters)
{
	FTunerRecoilParams P;
	P.VerticalKickDeg = 2.0f;
	P.HorizontalKickDeg = 0.0f;
	P.FirstShotScale = 1.0f;
	P.RecoveryDelay = 0.1f;
	P.RecoveryRateDegPerSec = 15.0f;
	constexpr double Dt = 1.0 / 60.0;

	FTunerRecoilState KickFirst;
	FTunerRecoilModel::ApplyShot(P, KickFirst, 0.0);
	for (int32 Tick = 1; Tick <= 7; ++Tick)
	{
		FTunerRecoilModel::Recover(P, KickFirst, Tick * Dt, Dt);
	}
	TestEqual(TEXT("tick 7: one frame recovered"), KickFirst.AccumPitch, 1.75, 1e-5);
	FTunerRecoilState RecoverFirst = KickFirst;

	FTunerRecoilModel::ApplyShot(P, KickFirst, 8 * Dt);
	const FVector2D SameFrame = FTunerRecoilModel::Recover(P, KickFirst, 8 * Dt, Dt);
	TestTrue(TEXT("kick then recover: no recovery on shot frame"), SameFrame.IsNearlyZero(1e-12));
	TestEqual(TEXT("kick first -> 3.75"), KickFirst.AccumPitch, 3.75, 1e-5);

	FTunerRecoilModel::Recover(P, RecoverFirst, 8 * Dt, Dt);
	FTunerRecoilModel::ApplyShot(P, RecoverFirst, 8 * Dt);
	TestEqual(TEXT("recover first -> 3.5 (one frame short, old burst order)"), RecoverFirst.AccumPitch, 3.5, 1e-5);
	return true;
}

// 회복 한도: 남은 누적(1.0)보다 많이 회복할 시간이 지나도 1.0만 되돌리고, 끝나면 발 번호 0. 그 뒤로는 0
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatRecoveryLimitTest, "LyraTuner.Combat.Recoil.RecoveryLimit", LyraTunerCombatTest::Flags)
bool FTunerCombatRecoveryLimitTest::RunTest(const FString& Parameters)
{
	FTunerRecoilParams P = LyraTunerCombatTest::RifleLike();
	FTunerRecoilState State;
	double SumPitch = 0.0;
	double SumYaw = 0.0;
	for (int32 i = 0; i < 5; ++i)
	{
		const FVector2D Kick = FTunerRecoilModel::ApplyShot(P, State, 0.1 * i);
		SumPitch += Kick.X;
		SumYaw += Kick.Y;
	}
	// 0.65 + 0.5×4 = 2.65
	TestEqual(TEXT("accum pitch 2.65"), SumPitch, 2.65, 1e-5);

	// 마지막 발 0.4 + 지연 0.15 이후 10초 -> 예산 수십 도지만 누적만큼만
	const FVector2D Back = FTunerRecoilModel::Recover(P, State, 10.0, 10.0);
	TestEqual(TEXT("recovered pitch = -accum"), Back.X, -SumPitch, 1e-6);
	TestEqual(TEXT("recovered yaw = -accum"), Back.Y, -SumYaw, 1e-6);
	TestEqual(TEXT("accum pitch 0"), State.AccumPitch, 0.0, 1e-9);
	TestEqual(TEXT("shot index reset"), State.ShotIndex, 0);
	TestTrue(TEXT("nothing more to recover"), FTunerRecoilModel::Recover(P, State, 11.0, 1.0).IsNearlyZero(1e-12));

	// 회복 후 다음 발은 다시 첫 발 배율
	TestEqual(TEXT("next shot is first shot"), FTunerRecoilModel::ApplyShot(P, State, 12.0).X, 0.65, 1e-5);
	return true;
}

// 잘못된 값 거부: NaN·음수·범위 밖, 점사 범위 밖. 정상 값은 통과
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatValidateTest, "LyraTuner.Combat.Recoil.Validate", LyraTunerCombatTest::Flags)
bool FTunerCombatValidateTest::RunTest(const FString& Parameters)
{
	FString Error;
	TestTrue(TEXT("rifle-like valid"), FTunerRecoilModel::Validate(LyraTunerCombatTest::RifleLike(), Error));

	auto Expect = [this](const TCHAR* Label, TFunctionRef<void(FTunerRecoilParams&)> Mutate)
	{
		FTunerRecoilParams P = LyraTunerCombatTest::RifleLike();
		Mutate(P);
		FString Why;
		TestFalse(Label, FTunerRecoilModel::Validate(P, Why));
		TestFalse(FString::Printf(TEXT("%s has reason"), Label), Why.IsEmpty());
	};
	Expect(TEXT("negative vertical"), [](FTunerRecoilParams& P) { P.VerticalKickDeg = -0.1f; });
	Expect(TEXT("NaN horizontal"), [](FTunerRecoilParams& P) { P.HorizontalKickDeg = std::numeric_limits<float>::quiet_NaN(); });
	Expect(TEXT("vertical > 10"), [](FTunerRecoilParams& P) { P.VerticalKickDeg = 10.5f; });
	Expect(TEXT("first shot > 5"), [](FTunerRecoilParams& P) { P.FirstShotScale = 6.0f; });
	Expect(TEXT("rate > 360"), [](FTunerRecoilParams& P) { P.RecoveryRateDegPerSec = 400.0f; });

	TestFalse(TEXT("burst -1"), FTunerRecoilModel::ValidateBurst(-1, 0.2f, Error));
	TestFalse(TEXT("burst 11"), FTunerRecoilModel::ValidateBurst(11, 0.2f, Error));
	TestFalse(TEXT("burst cooldown -1"), FTunerRecoilModel::ValidateBurst(3, -1.0f, Error));
	TestTrue(TEXT("burst 3 / 0.2"), FTunerRecoilModel::ValidateBurst(3, 0.2f, Error));

	UTunerCombatProfile* Profile = LyraTunerCombatTest::MakeProfile(AActor::StaticClass());
	TestTrue(TEXT("profile valid"), Profile->IsValidProfile(Error));
	Profile->BurstCount = 20;
	TestFalse(TEXT("profile with burst 20 invalid"), Profile->IsValidProfile(Error));
	return true;
}

// 프로필 없음 -> nullptr(반동 0)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatNoProfileTest, "LyraTuner.Combat.Resolver.NoProfile", LyraTunerCombatTest::Flags)
bool FTunerCombatNoProfileTest::RunTest(const FString& Parameters)
{
	UClass* Ranged = UGameplayAbility_Montage::StaticClass();
	FTunerCombatResolver Resolver;
	TestNull(TEXT("empty resolver"), Resolver.Resolve(Ranged, Ranged, APawn::StaticClass()));

	// 프로필은 APawn에만: 부모(AActor) 소스에는 적용 안 됨, 소스 없음도 nullptr
	const UTunerCombatProfile* Profile = LyraTunerCombatTest::MakeProfile(APawn::StaticClass());
	TestEqual(TEXT("one registered"), Resolver.SetProfiles({ Profile }), 1);
	TestNull(TEXT("parent class source has no profile"), Resolver.Resolve(Ranged, Ranged, AActor::StaticClass()));
	TestNull(TEXT("null source"), Resolver.Resolve(Ranged, Ranged, nullptr));
	TestTrue(TEXT("exact class has profile"), Resolver.Resolve(Ranged, Ranged, APawn::StaticClass()) == Profile);
	return true;
}

// 다른 어빌리티 커밋 무시: 원거리 기준의 자식이 아니면 프로필이 있어도 nullptr. 기준 클래스를 못 찾았을 때(nullptr)도 무시
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatIgnoreOtherAbilityTest, "LyraTuner.Combat.Resolver.IgnoreOtherAbility", LyraTunerCombatTest::Flags)
bool FTunerCombatIgnoreOtherAbilityTest::RunTest(const FString& Parameters)
{
	UClass* Ranged = UGameplayAbility_Montage::StaticClass();
	FTunerCombatResolver Resolver;
	const UTunerCombatProfile* Profile = LyraTunerCombatTest::MakeProfile(AActor::StaticClass());
	Resolver.SetProfiles({ Profile });
	TestNull(TEXT("non-ranged ability ignored"), Resolver.Resolve(UGameplayAbility::StaticClass(), Ranged, AActor::StaticClass()));
	TestNull(TEXT("ranged base missing -> ignored"), Resolver.Resolve(Ranged, nullptr, AActor::StaticClass()));
	TestNull(TEXT("null ability"), Resolver.Resolve(nullptr, Ranged, AActor::StaticClass()));
	TestTrue(TEXT("ranged ability applies"), Resolver.Resolve(Ranged, Ranged, AActor::StaticClass()) == Profile);
	return true;
}

// 부모 클래스 프로필이 자식 소스에 적용됨. 같은 클래스 프로필이 둘이면 먼저 것만
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatParentMatchTest, "LyraTuner.Combat.Resolver.ParentClassMatch", LyraTunerCombatTest::Flags)
bool FTunerCombatParentMatchTest::RunTest(const FString& Parameters)
{
	UClass* Ranged = UGameplayAbility_Montage::StaticClass();
	FTunerCombatResolver Resolver;
	const UTunerCombatProfile* ActorProfile = LyraTunerCombatTest::MakeProfile(AActor::StaticClass());
	const UTunerCombatProfile* Duplicate = LyraTunerCombatTest::MakeProfile(AActor::StaticClass(), 1.0f);
	AddExpectedMessagePlain(TEXT("프로필이 이미 있음"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestEqual(TEXT("duplicate not registered"), Resolver.SetProfiles({ ActorProfile, Duplicate }), 1);
	TestTrue(TEXT("pawn source uses actor profile"), Resolver.Resolve(Ranged, Ranged, APawn::StaticClass()) == ActorProfile);

	// 자식 클래스 프로필이 있으면 그것이 우선
	const UTunerCombatProfile* PawnProfile = LyraTunerCombatTest::MakeProfile(APawn::StaticClass());
	Resolver.SetProfiles({ ActorProfile, PawnProfile });
	TestTrue(TEXT("pawn profile wins"), Resolver.Resolve(Ranged, Ranged, APawn::StaticClass()) == PawnProfile);
	return true;
}

// 잘못된 값 프로필: 등록 거부, 경고는 SetProfiles를 두 번 불러도 1회
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatInvalidProfileTest, "LyraTuner.Combat.Resolver.InvalidProfileRejected", LyraTunerCombatTest::Flags)
bool FTunerCombatInvalidProfileTest::RunTest(const FString& Parameters)
{
	UClass* Ranged = UGameplayAbility_Montage::StaticClass();
	FTunerCombatResolver Resolver;
	UTunerCombatProfile* Bad = LyraTunerCombatTest::MakeProfile(AActor::StaticClass(), -1.0f);
	AddExpectedMessagePlain(TEXT("프로필 거부"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestEqual(TEXT("bad profile not registered"), Resolver.SetProfiles({ Bad }), 0);
	TestEqual(TEXT("still not registered on rebind"), Resolver.SetProfiles({ Bad }), 0);
	TestNull(TEXT("no recoil"), Resolver.Resolve(Ranged, Ranged, AActor::StaticClass()));
	return true;
}

// R1(S4): 커밋마다 다시 읽음. 같은 프로필 값을 바꾸면(승인 적용) 다음 발 킥 = 새 값(0.45 -> 0.24)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatRefreshTest, "LyraTuner.Combat.Refresh.NextShotUsesNewValue", LyraTunerCombatTest::Flags)
bool FTunerCombatRefreshTest::RunTest(const FString& Parameters)
{
	UTunerCombatProfile* Profile = LyraTunerCombatTest::MakeProfile(AActor::StaticClass(), 0.45f);
	FTunerRecoilParams Params;
	FString Error;
	TestTrue(TEXT("first read updated"), TunerRefreshRecoilParams(*Profile, false, Params, Error) == ETunerParamRefresh::Updated);
	TestEqual(TEXT("kick 0.45"), FTunerRecoilModel::ComputeKick(Params, 3).X, 0.45, 1e-5);

	Profile->VerticalKickDeg = 0.24f;
	TestTrue(TEXT("same profile updated"), TunerRefreshRecoilParams(*Profile, true, Params, Error) == ETunerParamRefresh::Updated);
	TestEqual(TEXT("next shot kick 0.24"), FTunerRecoilModel::ComputeKick(Params, 4).X, 0.24, 1e-5);
	TestEqual(TEXT("recovery rate kept from profile"), static_cast<double>(Params.RecoveryRateDegPerSec), 10.0, LyraTunerCombatTest::Tol);
	return true;
}

// R1 실패 경로: 같은 프로필 값이 잘못되면 마지막 정상 값 유지, 새 프로필이 잘못되면 거부(반동 없음). 값은 안 바뀜
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatRefreshInvalidTest, "LyraTuner.Combat.Refresh.InvalidKeepsOrRejects", LyraTunerCombatTest::Flags)
bool FTunerCombatRefreshInvalidTest::RunTest(const FString& Parameters)
{
	UTunerCombatProfile* Profile = LyraTunerCombatTest::MakeProfile(AActor::StaticClass(), 0.45f);
	FTunerRecoilParams Params;
	FString Error;
	TunerRefreshRecoilParams(*Profile, false, Params, Error);

	Profile->VerticalKickDeg = -1.0f;
	Error.Reset();
	TestTrue(TEXT("same profile invalid -> kept"), TunerRefreshRecoilParams(*Profile, true, Params, Error) == ETunerParamRefresh::KeptPrevious);
	TestFalse(TEXT("error reported"), Error.IsEmpty());
	TestEqual(TEXT("kept 0.45"), static_cast<double>(Params.VerticalKickDeg), 0.45, 1e-5);

	Profile->VerticalKickDeg = 20.0f; // 범위 밖(최대 10)
	TestTrue(TEXT("new profile invalid -> rejected"), TunerRefreshRecoilParams(*Profile, false, Params, Error) == ETunerParamRefresh::Rejected);
	TestEqual(TEXT("still 0.45"), static_cast<double>(Params.VerticalKickDeg), 0.45, 1e-5);
	return true;
}

// 클래스 못 찾음: nullptr, 경고 1회(두 번 불러도). 있는 클래스는 찾음
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatClassLookupTest, "LyraTuner.Combat.Resolver.ClassMissingWarnOnce", LyraTunerCombatTest::Flags)
bool FTunerCombatClassLookupTest::RunTest(const FString& Parameters)
{
	FTunerClassLookup Missing(TEXT("/Script/NoSuchModule.NoSuchRangedAbility"));
	AddExpectedMessagePlain(TEXT("클래스를 찾지 못함: /Script/NoSuchModule.NoSuchRangedAbility"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestNull(TEXT("missing first"), Missing.Get());
	TestNull(TEXT("missing second"), Missing.Get());
	TestTrue(TEXT("warned"), Missing.HasWarned());

	FTunerClassLookup Actor(TEXT("/Script/Engine.Actor"));
	TestTrue(TEXT("engine actor found"), Actor.Get() == AActor::StaticClass());
	TestFalse(TEXT("no warning for found class"), Actor.HasWarned());
	return true;
}

// 프로필 생성 입력 검증: 잘못된 Id·경로·값이면 에셋을 쓰지 않고 에러. 기본 첫 값(Rifle, Pistol)은 유효
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCombatCreateValidateTest, "LyraTuner.Combat.Create.RejectsBadInput", LyraTunerCombatTest::Flags)
bool FTunerCombatCreateValidateTest::RunTest(const FString& Parameters)
{
	FString Error;
	const FTunerCombatProfileSpec Rifle = LyraTuner::DefaultCombatProfileSpec(TEXT("Rifle"));
	const FTunerCombatProfileSpec Pistol = LyraTuner::DefaultCombatProfileSpec(TEXT("Pistol"));
	TestTrue(TEXT("rifle default valid"), LyraTuner::ValidateCombatProfileSpec(Rifle, Error));
	TestTrue(TEXT("pistol default valid"), LyraTuner::ValidateCombatProfileSpec(Pistol, Error));
	TestTrue(TEXT("unknown id -> empty spec"), LyraTuner::DefaultCombatProfileSpec(TEXT("Shotgun")).WeaponId.IsEmpty());
	TestEqual(TEXT("package name"), LyraTuner::CombatProfilePackageName(TEXT("Rifle")), FString(TEXT("/LyraTuner/Combat/CP_Rifle")));

	FTunerCombatProfileSpec BadId = Rifle;
	BadId.WeaponId = TEXT("Ri fle");
	TestFalse(TEXT("space in id"), LyraTuner::ValidateCombatProfileSpec(BadId, Error));
	FTunerCombatProfileSpec BadPath = Rifle;
	BadPath.WeaponInstanceClassPath = TEXT("B_WeaponInstance_Rifle");
	TestFalse(TEXT("path without / and ."), LyraTuner::ValidateCombatProfileSpec(BadPath, Error));

	// 값이 잘못된 스펙은 Create가 에셋을 쓰지 않음
	FTunerCombatProfileSpec BadValue = Rifle;
	BadValue.WeaponId = TEXT("_TestBadValue");
	BadValue.Recoil.RecoveryRateDegPerSec = -5.0f;
	TestTrue(TEXT("create rejects bad value"), LyraTuner::CreateCombatProfile(BadValue).HasError());
	TestFalse(TEXT("no package written"), FPackageName::DoesPackageExist(LyraTuner::CombatProfilePackageName(BadValue.WeaponId)));

	// 없는 클래스도 에셋을 쓰지 않음
	FTunerCombatProfileSpec MissingClass = Rifle;
	MissingClass.WeaponId = TEXT("_TestMissingClass");
	MissingClass.WeaponInstanceClassPath = TEXT("/LyraTuner/NoSuch/B_NoSuch.B_NoSuch_C");
	TestTrue(TEXT("create rejects missing class"), LyraTuner::CreateCombatProfile(MissingClass).HasError());
	TestFalse(TEXT("no package written (missing class)"), FPackageName::DoesPackageExist(LyraTuner::CombatProfilePackageName(MissingClass.WeaponId)));
	return true;
}

/**
 * 수동 전용: Rifle·Pistol 프로필 에셋을 /LyraTuner/Combat/에 만들고 저장·p4 add한다(이미 있으면 건너뜀).
 * 이름이 "LyraTuner."로 시작하지 않아 일반 테스트 실행에 포함되지 않는다.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCreateCombatProfilesManual, "LyraTunerManual.CreateCombatProfiles", LyraTunerCombatTest::Flags)
bool FTunerCreateCombatProfilesManual::RunTest(const FString& Parameters)
{
	for (const TCHAR* Id : { TEXT("Rifle"), TEXT("Pistol") })
	{
		const FString PackageName = LyraTuner::CombatProfilePackageName(Id);
		if (FPackageName::DoesPackageExist(PackageName))
		{
			AddInfo(FString::Printf(TEXT("%s 이미 있음 -> 건너뜀"), *PackageName));
			continue;
		}
		TValueOrError<FString, FString> Result = LyraTuner::CreateCombatProfile(LyraTuner::DefaultCombatProfileSpec(Id));
		if (Result.HasError())
		{
			AddError(FString::Printf(TEXT("%s: %s"), Id, *Result.GetError()));
			continue;
		}
		AddInfo(FString::Printf(TEXT("생성 %s"), *Result.GetValue()));
	}
	return true;
}

#endif

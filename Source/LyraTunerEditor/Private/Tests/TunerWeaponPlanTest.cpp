#include "Misc/AutomationTest.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/PackageName.h"
#include "SourceControlHelpers.h"
#include "TunerStatOps.h"
#include "TunerWeaponPlan.h"

#if WITH_DEV_AUTOMATION_TESTS

/** v0.6 S2: 레시피 검사와 생성 계획. 쓰기 없음. */
namespace LyraTunerWeaponPlanTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FTunerWeaponRecipe MakePlanRevolver()
	{
		FTunerWeaponRecipe R;
		R.NewWeaponId = TEXT("PlanRevolver");
		R.BaseWeapon = TEXT("Pistol");
		R.StatOverrides = { { TEXT("Pistol.Damage"), 30.0 }, { TEXT("Pistol.AimingSpreadMultiplier"), 0.3 }, { TEXT("Pistol.MagazineSize"), 6.0 } };
		R.Reason = TEXT("test");
		return R;
	}

	/** 실패를 기대하고 오류 문구에 Keyword가 있는지 본다. */
	void ExpectReject(FAutomationTestBase& Test, const TCHAR* What, const FTunerWeaponRecipe& Recipe, const TCHAR* Keyword,
		const FTunerWeaponPlanEnv& Env = FTunerWeaponPlanEnv())
	{
		TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe, Env);
		if (Test.TestTrue(FString::Printf(TEXT("%s rejected"), What), Plan.HasError()))
		{
			Test.TestTrue(FString::Printf(TEXT("%s error mentions '%s' (%s)"), What, Keyword, *Plan.GetError()),
				Plan.GetError().Contains(Keyword));
		}
	}

	/** 계획 전후 비교용: dirty 패키지, 생성 폴더 디스크 존재, 관련 파일의 리비전 컨트롤 상태. */
	struct FSnapshot
	{
		TArray<FString> DirtyPackages;
		TArray<bool> FoldersOnDisk;
		TArray<FString> SccStates;

			};

	FSnapshot TakeSnapshot(const TArray<FString>& Folders, const TArray<FString>& Packages)
	{
		FSnapshot S;
		TArray<UPackage*> Dirty;
		FEditorFileUtils::GetDirtyPackages(Dirty);
		for (const UPackage* Package : Dirty)
		{
			S.DirtyPackages.Add(Package->GetName());
		}
		S.DirtyPackages.Sort();

		for (const FString& Folder : Folders)
		{
			FString Filename;
			S.FoldersOnDisk.Add(FPackageName::TryConvertLongPackageNameToFilename(Folder, Filename)
				&& IFileManager::Get().DirectoryExists(*Filename));
		}

		if (ISourceControlModule::Get().IsEnabled())
		{
			ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
			for (const FString& Package : Packages)
			{
				const FString File = SourceControlHelpers::PackageFilename(Package);
				FSourceControlStatePtr State = Provider.GetState(File, EStateCacheUsage::ForceUpdate);
				S.SccStates.Add(State.IsValid()
					? FString::Printf(TEXT("%s added=%d checkedout=%d"), *Package, State->IsAdded() ? 1 : 0, State->IsCheckedOut() ? 1 : 0)
					: FString::Printf(TEXT("%s none"), *Package));
			}
		}
		return S;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanUnknownBaseTest, "LyraTuner.Weapon.Plan.RejectUnknownBase", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanUnknownBaseTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	for (const TCHAR* Base : { TEXT("Shotgun"), TEXT("Rifle"), TEXT("") })
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.BaseWeapon = Base;
		R.StatOverrides.Reset();
		ExpectReject(*this, *FString::Printf(TEXT("Base '%s'"), Base), R, TEXT("Unknown base weapon"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanBadNameTest, "LyraTuner.Weapon.Plan.RejectBadName", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanBadNameTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	const FString TooLong = FString::ChrN(33, TEXT('A'));
	for (const FString& Id : { FString(), FString(TEXT("R")), FString(TEXT("1Gun")), FString(TEXT("Re volver")), FString(TEXT("_Test")),
		FString(TEXT("Pistol")), FString(TEXT("rifle")), FString(TEXT("리볼버")), FString(TEXT("PlanRevolver/X")), TooLong })
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.NewWeaponId = Id;
		ExpectReject(*this, *FString::Printf(TEXT("Id '%s'"), *Id), R, TEXT("Invalid weapon id"));
	}
	TestTrue(TEXT("PlanRevolver is a valid id"), LyraTuner::Weapon::CheckWeaponId(TEXT("PlanRevolver")).HasValue());
	TestTrue(TEXT("PlanRevolver2 is a valid id"), LyraTuner::Weapon::CheckWeaponId(TEXT("PlanRevolver2")).HasValue());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanFolderExistsTest, "LyraTuner.Weapon.Plan.RejectExistingFolder", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanFolderExistsTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	FTunerWeaponPlanEnv Env;
	TArray<FString> Asked;
	Env.FolderExists = [&Asked](const FString& Folder)
	{
		Asked.Add(Folder);
		return Folder == TEXT("/LyraTuner/Generated/PlanRevolver");
	};
	ExpectReject(*this, TEXT("Existing folder"), MakePlanRevolver(), TEXT("Target folder exists"), Env);
	TestEqual(TEXT("Folder checked once"), Asked.Num(), 1);

	// 다른 이름은 같은 가짜 환경에서 통과.
	FTunerWeaponRecipe Other = MakePlanRevolver();
	Other.NewWeaponId = TEXT("PlanMagnum"); // 실제 Magnum(S5 생성)과 겹치지 않게
	TestTrue(TEXT("Other id passes with fake env"), LyraTuner::Weapon::PlanWeapon(Other, Env).HasValue());

	// 실제 검사: 디스크에 있는 플러그인 콘텐츠 폴더를 생성 루트로 쓰면 거부.
	FTunerWeaponPlanEnv Real;
	Real.DestRoot = TEXT("/LyraTuner");
	FTunerWeaponRecipe Maps = MakePlanRevolver();
	Maps.NewWeaponId = TEXT("Maps");
	ExpectReject(*this, TEXT("Real existing folder /LyraTuner/Maps"), Maps, TEXT("Target folder exists"), Real);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanUnsupportedStatTest, "LyraTuner.Weapon.Plan.RejectUnsupportedStat", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanUnsupportedStatTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.StatOverrides = { { TEXT("Rifle.Damage"), 20.0 } };
		ExpectReject(*this, TEXT("Other weapon stat"), R, TEXT("Unsupported stat"));
	}
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.StatOverrides = { { TEXT("Pistol.FireRate"), 1.0 } };
		ExpectReject(*this, TEXT("Unknown stat"), R, TEXT("Unsupported stat"));
	}
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.StatOverrides = { { TEXT("Pistol.Damage"), 20.0 }, { TEXT("Pistol.Damage"), 25.0 } };
		ExpectReject(*this, TEXT("Duplicated stat"), R, TEXT("duplicated"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanOutOfRangeTest, "LyraTuner.Weapon.Plan.RejectOutOfRange", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanOutOfRangeTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	const TPair<const TCHAR*, double> Cases[] =
	{
		{ TEXT("Pistol.Damage"), 100.0 },
		{ TEXT("Pistol.Damage"), 1.0 },
		{ TEXT("Pistol.MagazineSize"), 2.0 },
		{ TEXT("Pistol.HeatPerShot"), FPlatformMath::Sqrt(-1.0) },
	};
	for (const TPair<const TCHAR*, double>& Case : Cases)
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.StatOverrides = { { Case.Key, Case.Value } };
		const bool bFinite = FMath::IsFinite(Case.Value);
		ExpectReject(*this, *FString::Printf(TEXT("%s=%g"), Case.Key, Case.Value), R, bFinite ? TEXT("out of range") : TEXT("not finite"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanUnknownSourceTest, "LyraTuner.Weapon.Plan.RejectUnknownSource", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanUnknownSourceTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	FTunerWeaponRecipe R = MakePlanRevolver();
	R.SourceIds = { TEXT("no-such-doc#1") };
	TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(R);
	if (TestTrue(TEXT("Unknown source rejected"), Plan.HasError()))
	{
		TestTrue(FString::Printf(TEXT("Error names the id (%s)"), *Plan.GetError()), Plan.GetError().Contains(TEXT("no-such-doc#1")));
	}
	R.SourceIds = { TEXT("") };
	TestTrue(TEXT("Empty source id rejected"), LyraTuner::Weapon::PlanWeapon(R).HasError());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanPistolTest, "LyraTuner.Weapon.Plan.Pistol", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanPistolTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	TValueOrError<FTunerWeaponPlan, FString> Result = LyraTuner::Weapon::PlanWeapon(MakePlanRevolver());
	if (!TestTrue(FString::Printf(TEXT("Plan ok (%s)"), Result.HasError() ? *Result.GetError() : TEXT("")), Result.HasValue()))
	{
		return false;
	}
	const FTunerWeaponPlan& Plan = Result.GetValue();
	TestEqual(TEXT("Dest folder"), Plan.DestFolder, FString(TEXT("/LyraTuner/Generated/PlanRevolver")));

	// 복제 표: 이름 대응
	const TCHAR* Expected[] = { TEXT("ID_PlanRevolver"), TEXT("WID_PlanRevolver"), TEXT("B_WeaponInstance_PlanRevolver"),
		TEXT("AbilitySet_ShooterPlanRevolver"), TEXT("GA_Weapon_Fire_PlanRevolver"), TEXT("GE_Damage_PlanRevolver") };
	if (TestEqual(TEXT("6 copies"), Plan.Copies.Num(), 6))
	{
		for (int32 i = 0; i < 6; ++i)
		{
			TestEqual(*FString::Printf(TEXT("Copy %d"), i), Plan.Copies[i].DestPackage,
				FString::Printf(TEXT("/LyraTuner/Generated/PlanRevolver/%s"), Expected[i]));
			TestFalse(*FString::Printf(TEXT("Source %d is not in Generated"), i), Plan.Copies[i].SourcePackage.StartsWith(TEXT("/LyraTuner/")));
		}
	}

	// 교체될 참조: ID -> WID(디스크 의존성), GA -> GE(상속 재연결)
	const bool bIdToWid = Plan.Rewires.ContainsByPredicate([](const FTunerWeaponRef& R)
	{
		return !R.bInherited && R.Referencer.EndsWith(TEXT("/ID_PlanRevolver")) && R.NewTarget.EndsWith(TEXT("/WID_PlanRevolver"));
	});
	TestTrue(TEXT("Rewire ID -> WID"), bIdToWid);
	const FTunerWeaponRef* Inherited = Plan.Rewires.FindByPredicate([](const FTunerWeaponRef& R) { return R.bInherited; });
	if (TestNotNull(TEXT("Inherited rewire listed"), Inherited))
	{
		TestTrue(TEXT("Inherited from GA"), Inherited->Referencer.EndsWith(TEXT("/GA_Weapon_Fire_PlanRevolver")));
		TestEqual(TEXT("Inherited to GE copy"), Inherited->NewTarget, FString(TEXT("/LyraTuner/Generated/PlanRevolver/GE_Damage_PlanRevolver")));
		TestEqual(TEXT("Inherited property"), Inherited->PropertyName, FName(TEXT("GE_Damage")));
	}
	for (const FTunerWeaponRef& R : Plan.Rewires)
	{
		TestTrue(*FString::Printf(TEXT("Rewire target in dest folder: %s"), *R.NewTarget), R.NewTarget.StartsWith(Plan.DestFolder + TEXT("/")));
	}

	// 공유 참조: 부모 BP는 원본 그대로, 공유 목록에 복제 대상 원본이 없어야 함
	auto HasShared = [&Plan](const TCHAR* Suffix)
	{
		return Plan.Shared.ContainsByPredicate([Suffix](const FTunerWeaponRef& R) { return R.OriginalTarget.EndsWith(Suffix); });
	};
	TestTrue(TEXT("Shares B_WeaponInstance_Base"), HasShared(TEXT("/B_WeaponInstance_Base")));
	TestTrue(TEXT("Shares GA_Weapon_Fire"), HasShared(TEXT("/GA_Weapon_Fire")));
	for (const FTunerWeaponRef& R : Plan.Shared)
	{
		TestTrue(*FString::Printf(TEXT("Shared has no new target: %s"), *R.OriginalTarget), R.NewTarget.IsEmpty());
		const bool bIsCopySource = Plan.Copies.ContainsByPredicate([&R](const FTunerWeaponCopyEntry& C) { return C.SourcePackage == R.OriginalTarget; });
		TestFalse(*FString::Printf(TEXT("Shared is not a copy source: %s"), *R.OriginalTarget), bIsCopySource);
	}

	// 수치 변경 전후
	const FTunerWeaponStatChange* Damage = Plan.StatChanges.FindByPredicate(
		[](const FTunerWeaponStatChange& C) { return C.BaseStatId == FName(TEXT("Pistol.Damage")); });
	TestEqual(TEXT("3 stat changes"), Plan.StatChanges.Num(), 3);
	if (TestNotNull(TEXT("Damage change"), Damage))
	{
		TestEqual(TEXT("New stat id"), Damage->NewStatId, FName(TEXT("PlanRevolver.Damage")));
		TestEqual(TEXT("New object path"), Damage->NewObjectPath,
			FString(TEXT("/LyraTuner/Generated/PlanRevolver/GE_Damage_PlanRevolver.GE_Damage_PlanRevolver_C")));
		TValueOrError<double, FString> Current = LyraTuner::ReadStat(TEXT("Pistol.Damage"));
		if (TestTrue(TEXT("Read pistol damage"), Current.HasValue()))
		{
			TestEqual(TEXT("Old = current"), Damage->OldValue, Current.GetValue());
			TestTrue(TEXT("Test assumes damage goes up"), Damage->OldValue < 30.0);
		}
		TestEqual(TEXT("New value"), Damage->NewValue, 30.0);
	}

	// 미리보기: 데미지가 올라가면 한 발 데미지 증가·처치 발 수 같거나 감소, 조준 배율이 내려가면 퍼짐 감소.
	// (권총 조준 10발은 2발째부터 heat 상한에 포화돼 HeatPerShot는 시뮬 결과를 바꾸지 않는다. S2에서 확인)
	TestTrue(TEXT("Damage per shot up"), Plan.KillAfter.DamagePerShotBody > Plan.KillBefore.DamagePerShotBody);
	TestTrue(TEXT("Shots to kill computed"), Plan.KillBefore.ShotsToKillBody > 0 && Plan.KillAfter.ShotsToKillBody > 0);
	TestTrue(TEXT("Shots to kill not more"), Plan.KillAfter.ShotsToKillBody <= Plan.KillBefore.ShotsToKillBody);
	TestTrue(TEXT("Spread simulated"), Plan.SpreadBefore.MaxShotDeg > 0.0);
	TestTrue(TEXT("Aiming multiplier down -> last shot spread down"), Plan.SpreadAfter.LastShotDeg < Plan.SpreadBefore.LastShotDeg);
	TestTrue(TEXT("Aiming multiplier down -> mean spread down"), Plan.SpreadAfter.MeanShotDeg < Plan.SpreadBefore.MeanShotDeg);

	TestTrue(TEXT("Markdown has inherited note"), Plan.Markdown.Contains(TEXT("GE_Damage")));
	TestTrue(TEXT("Markdown says designer-specified"), Plan.Markdown.Contains(TEXT("기획자 지정")));
	TestTrue(TEXT("Designer-specified source"), Plan.Sources.IsEmpty());
	TOptional<FTunerWeaponPlan> Stored = LyraTuner::Weapon::FindWeaponPlan(Plan.PlanId);
	TestTrue(TEXT("Plan stored"), Stored.IsSet() && Stored->Recipe.NewWeaponId == TEXT("PlanRevolver"));
	TestFalse(TEXT("Unknown plan id"), LyraTuner::Weapon::FindWeaponPlan(FGuid::NewGuid()).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanNoWritesTest, "LyraTuner.Weapon.Plan.NoWrites", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanNoWritesTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	const FTunerWeaponCopyTable* Table = LyraTuner::Weapon::FindCopyTable(TEXT("Pistol"));
	if (!TestNotNull(TEXT("Pistol copy table"), Table))
	{
		return false;
	}
	const FString DestFolder = TEXT("/LyraTuner/Generated/PlanRevolver");
	TArray<FString> Packages;
	for (const FTunerWeaponCopySource& Source : Table->Copies)
	{
		Packages.Add(Source.SourcePackage);
		Packages.Add(LyraTuner::Weapon::MakeDestPackageName(Source.SourcePackage, TEXT("Pistol"), TEXT("PlanRevolver"), DestFolder).GetValue());
	}
	const TArray<FString> Folders = { TEXT("/LyraTuner/Generated"), DestFolder };
	AddInfo(FString::Printf(TEXT("SCC enabled=%d, %d packages"), ISourceControlModule::Get().IsEnabled() ? 1 : 0, Packages.Num()));

	const FSnapshot Before = TakeSnapshot(Folders, Packages);
	TValueOrError<FTunerWeaponPlan, FString> Ok = LyraTuner::Weapon::PlanWeapon(MakePlanRevolver());
	TestTrue(TEXT("Plan ok"), Ok.HasValue());
	FTunerWeaponRecipe Bad = MakePlanRevolver();
	Bad.StatOverrides = { { TEXT("Pistol.Damage"), 100.0 } };
	TestTrue(TEXT("Rejected plan"), LyraTuner::Weapon::PlanWeapon(Bad).HasError());
	const FSnapshot After = TakeSnapshot(Folders, Packages);

	TestTrue(TEXT("Dirty packages unchanged"), After.DirtyPackages == Before.DirtyPackages);
	TestTrue(TEXT("Folders on disk unchanged"), After.FoldersOnDisk == Before.FoldersOnDisk);
	TestTrue(TEXT("SCC states unchanged"), After.SccStates == Before.SccStates);
	TestFalse(TEXT("Dest folder not on disk"), After.FoldersOnDisk.Last());
	for (const FString& State : After.SccStates)
	{
		TestFalse(*FString::Printf(TEXT("Not opened: %s"), *State), State.Contains(TEXT("added=1")) || State.Contains(TEXT("checkedout=1")));
	}
	return true;
}

// --- v0.6 S6.5: 외형 복제(Tint) ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanTintTest, "LyraTuner.Weapon.Plan.Tint", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanTintTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	const FTunerWeaponCopyTable* Table = LyraTuner::Weapon::FindCopyTable(TEXT("Pistol"));
	if (!TestNotNull(TEXT("Pistol table"), Table))
	{
		return false;
	}
	TestEqual(TEXT("appearance copies"), Table->AppearanceCopies.Num(), 3);
	TestEqual(TEXT("appearance links"), Table->AppearanceChain.Num(), 3);

	// Tint 없음 = 기존 동작(수치 사슬 6개, 외형 공유).
	TValueOrError<FTunerWeaponPlan, FString> Shared = LyraTuner::Weapon::PlanWeapon(MakePlanRevolver());
	if (TestTrue(TEXT("plan without tint"), Shared.HasValue()))
	{
		TestEqual(TEXT("no tint: 6 copies"), Shared.GetValue().Copies.Num(), Table->Copies.Num());
		TestFalse(TEXT("no tint: appearance shared"), Shared.GetValue().bCopyAppearance);
		TestTrue(TEXT("no tint: B_Pistol shared"), Shared.GetValue().Shared.ContainsByPredicate(
			[](const FTunerWeaponRef& R) { return R.OriginalTarget == TEXT("/ShooterCore/Weapons/Pistol/B_Pistol"); }));
	}

	FTunerWeaponRecipe Recipe = MakePlanRevolver();
	Recipe.Tint = TEXT("#ff2020");
	TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe);
	if (!TestTrue(TEXT("plan with tint"), Plan.HasValue()))
	{
		AddError(Plan.GetError());
		return false;
	}
	const FTunerWeaponPlan& P = Plan.GetValue();
	TestTrue(TEXT("appearance copied"), P.bCopyAppearance);
	TestEqual(TEXT("9 copies"), P.Copies.Num(), Table->Copies.Num() + Table->AppearanceCopies.Num());
	TestEqual(TEXT("tint parameter"), P.TintParameter, FName(TEXT("Team.WeaponTint")));
	TestTrue(TEXT("tint color (sRGB #FF2020 -> linear)"), P.TintColor.Equals(FLinearColor(FColor(0xFF, 0x20, 0x20)), 1e-4f));

	auto DestOf = [&P](const TCHAR* Role) -> FString
	{
		const FTunerWeaponCopyEntry* E = P.Copies.FindByPredicate([Role](const FTunerWeaponCopyEntry& C) { return C.Role == FName(Role); });
		return E ? E->DestPackage : FString();
	};
	TestEqual(TEXT("B_ name"), DestOf(TEXT("WeaponActor")), FString(TEXT("/LyraTuner/Generated/PlanRevolver/B_PlanRevolver")));
	TestEqual(TEXT("SK_ name"), DestOf(TEXT("Mesh")), FString(TEXT("/LyraTuner/Generated/PlanRevolver/SK_PlanRevolver")));
	TestEqual(TEXT("MI_ name"), DestOf(TEXT("Material")), FString(TEXT("/LyraTuner/Generated/PlanRevolver/MI_Weapon_PlanRevolver")));

	// 교체될 참조: WID -> B_, B_ -> SK, SK -> MI(디스크 의존성 기준).
	auto HasRewire = [&P](const FString& From, const FString& To)
	{
		return P.Rewires.ContainsByPredicate([&](const FTunerWeaponRef& R) { return R.Referencer == From && R.NewTarget == To && !R.bInherited; });
	};
	TestTrue(TEXT("WID -> B_ rewired"), HasRewire(DestOf(TEXT("EquipmentDefinition")), DestOf(TEXT("WeaponActor"))));
	TestTrue(TEXT("B_ -> SK rewired"), HasRewire(DestOf(TEXT("WeaponActor")), DestOf(TEXT("Mesh"))));
	TestTrue(TEXT("SK -> MI rewired"), HasRewire(DestOf(TEXT("Mesh")), DestOf(TEXT("Material"))));
	TestFalse(TEXT("B_Pistol no longer shared"), P.Shared.ContainsByPredicate(
		[](const FTunerWeaponRef& R) { return R.OriginalTarget == TEXT("/ShooterCore/Weapons/Pistol/B_Pistol"); }));
	TestTrue(TEXT("markdown mentions tint"), P.Markdown.Contains(TEXT("#FF2020")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanBadTintTest, "LyraTuner.Weapon.Plan.RejectBadTint", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanBadTintTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	for (const TCHAR* Tint : { TEXT("red"), TEXT("#12345"), TEXT("#1234567"), TEXT("123456"), TEXT("#GG0000"), TEXT(" #FF0000") })
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.Tint = Tint;
		ExpectReject(*this, *FString::Printf(TEXT("Tint '%s'"), Tint), R, TEXT("Invalid tint"));
	}
	TestTrue(TEXT("ParseTint('') unset"), LyraTuner::Weapon::ParseTint(FString()).HasValue()
		&& !LyraTuner::Weapon::ParseTint(FString()).GetValue().IsSet());
	return true;
}

// ---- v0.7 S6: 레시피 Combat(전투 프로필 복제) ----

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanCombatTest, "LyraTuner.Weapon.Plan.Combat", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanCombatTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	const FTunerWeaponCopyTable* Table = LyraTuner::Weapon::FindCopyTable(TEXT("Pistol"));
	if (!TestNotNull(TEXT("Pistol table"), Table))
	{
		return false;
	}
	TestEqual(TEXT("combat copies"), Table->CombatCopies.Num(), 1);

	// Combat 없음 = v0.6 동작(프로필 없음).
	TValueOrError<FTunerWeaponPlan, FString> NoCombat = LyraTuner::Weapon::PlanWeapon(MakePlanRevolver());
	if (TestTrue(TEXT("plan without combat"), NoCombat.HasValue()))
	{
		TestFalse(TEXT("no combat: not copied"), NoCombat.GetValue().bCopyCombat);
		TestFalse(TEXT("no combat: no CP copy"), NoCombat.GetValue().Copies.ContainsByPredicate(
			[](const FTunerWeaponCopyEntry& C) { return C.Role == LyraTuner::Weapon::CombatProfileRole; }));
		TestTrue(TEXT("no combat: markdown"), NoCombat.GetValue().Markdown.Contains(TEXT("전투 프로필: 없음")));
	}

	// 반동만: 수직 킥 1.2 -> 1.5
	{
		FTunerWeaponRecipe Recipe = MakePlanRevolver();
		Recipe.Combat = { { TEXT("Pistol.RecoilVerticalKick"), 1.5 } };
		TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe);
		if (!TestTrue(TEXT("plan with recoil"), Plan.HasValue()))
		{
			AddError(Plan.GetError());
			return false;
		}
		const FTunerWeaponPlan& P = Plan.GetValue();
		TestTrue(TEXT("combat copied"), P.bCopyCombat);
		TestEqual(TEXT("7 copies"), P.Copies.Num(), Table->Copies.Num() + 1);
		const FTunerWeaponCopyEntry* Cp = P.Copies.FindByPredicate(
			[](const FTunerWeaponCopyEntry& C) { return C.Role == LyraTuner::Weapon::CombatProfileRole; });
		TestEqual(TEXT("CP dest"), Cp ? Cp->DestPackage : FString(), FString(TEXT("/LyraTuner/Generated/PlanRevolver/CP_PlanRevolver")));
		TestEqual(TEXT("CP source"), Cp ? Cp->SourcePackage : FString(), FString(TEXT("/LyraTuner/Combat/CP_Pistol")));
		TestEqual(TEXT("profile target class"), P.CombatInstanceClassPath,
			FString(TEXT("/LyraTuner/Generated/PlanRevolver/B_WeaponInstance_PlanRevolver.B_WeaponInstance_PlanRevolver_C")));
		const FTunerWeaponStatChange* Change = P.StatChanges.FindByPredicate(
			[](const FTunerWeaponStatChange& C) { return C.NewStatId == FName(TEXT("PlanRevolver.RecoilVerticalKick")); });
		if (TestNotNull(TEXT("recoil stat change"), Change))
		{
			TestEqual(TEXT("old value = CP_Pistol"), Change->OldValue, 1.2, 1e-6);
			TestEqual(TEXT("new value"), Change->NewValue, 1.5);
			TestEqual(TEXT("object path in CP copy"), Change->NewObjectPath, FString(TEXT("/LyraTuner/Generated/PlanRevolver/CP_PlanRevolver.CP_PlanRevolver")));
		}
		TestTrue(TEXT("preview: stronger kick accumulates more"), P.CombatAfter.VerticalAccumDeg > P.CombatBefore.VerticalAccumDeg + 0.1);
		TestEqual(TEXT("preview: no burst"), P.CombatAfter.BurstCount, 0);
		TestTrue(TEXT("markdown combat section"), P.Markdown.Contains(TEXT("### 전투 프로필")));
		LyraTuner::Weapon::TakeWeaponPlan(P.PlanId);
	}

	// 점사: 3발, 쿨다운 0.3
	{
		FTunerWeaponRecipe Recipe = MakePlanRevolver();
		Recipe.Combat = { { TEXT("Pistol.BurstCount"), 3.0 }, { TEXT("Pistol.BurstCooldown"), 0.3 } };
		TValueOrError<FTunerWeaponPlan, FString> Plan = LyraTuner::Weapon::PlanWeapon(Recipe);
		if (TestTrue(TEXT("plan with burst"), Plan.HasValue()))
		{
			const FTunerWeaponPlan& P = Plan.GetValue();
			TestEqual(TEXT("burst before"), P.CombatBefore.BurstCount, 0);
			TestEqual(TEXT("burst after"), P.CombatAfter.BurstCount, 3);
			TestTrue(TEXT("burst cycle time"), P.CombatAfter.BurstCycleTimeSecs > 0.3);
			TestEqual(TEXT("2 combat changes + 3 stat changes"), P.StatChanges.Num(), 5);
			LyraTuner::Weapon::TakeWeaponPlan(P.PlanId);
		}
		else
		{
			AddError(Plan.GetError());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponPlanRejectCombatTest, "LyraTuner.Weapon.Plan.RejectCombat", LyraTunerWeaponPlanTest::Flags)

bool FTunerWeaponPlanRejectCombatTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerWeaponPlanTest;
	struct FCase
	{
		const TCHAR* What;
		TArray<FTunerStatOverride> Stats;
		TArray<FTunerStatOverride> Combat;
		const TCHAR* Keyword;
	};
	const FCase Cases[] =
	{
		// 안전 범위 밖(첫 값 1.2의 0.5~2.5배 = 0.6~3.0, 점사 0~5 정수, 쿨다운 0.1~1.0)
		{ TEXT("kick 5.0"), {}, { { TEXT("Pistol.RecoilVerticalKick"), 5.0 } }, TEXT("out of range") },
		{ TEXT("burst 6"), {}, { { TEXT("Pistol.BurstCount"), 6.0 } }, TEXT("out of range") },
		{ TEXT("burst 2.5"), {}, { { TEXT("Pistol.BurstCount"), 2.5 } }, TEXT("not an integer") },
		{ TEXT("cooldown 0"), {}, { { TEXT("Pistol.BurstCooldown"), 0.0 } }, TEXT("out of range") },
		// 전투 스탯이 아님 / 다른 무기
		{ TEXT("damage in Combat"), {}, { { TEXT("Pistol.Damage"), 30.0 } }, TEXT("Unsupported combat stat") },
		{ TEXT("rifle kick"), {}, { { TEXT("Rifle.RecoilVerticalKick"), 0.4 } }, TEXT("Unsupported combat stat") },
		{ TEXT("unknown"), {}, { { TEXT("Pistol.RecoilFoo"), 1.0 } }, TEXT("Unsupported combat stat") },
		{ TEXT("duplicate"), {}, { { TEXT("Pistol.BurstCount"), 3.0 }, { TEXT("Pistol.BurstCount"), 2.0 } }, TEXT("duplicated") },
		// 전투 스탯을 StatOverrides에(Combat 없음 / 있음 / 같은 스탯 양쪽)
		{ TEXT("recoil in StatOverrides"), { { TEXT("Pistol.RecoilVerticalKick"), 1.5 } }, {}, TEXT("must be in Recipe.Combat") },
		{ TEXT("burst in StatOverrides with Combat"), { { TEXT("Pistol.BurstCount"), 3.0 } },
			{ { TEXT("Pistol.RecoilVerticalKick"), 1.5 } }, TEXT("must be in Recipe.Combat") },
		{ TEXT("same stat in both"), { { TEXT("Pistol.RecoilVerticalKick"), 1.5 } },
			{ { TEXT("Pistol.RecoilVerticalKick"), 1.5 } }, TEXT("must be in Recipe.Combat") },
	};
	for (const FCase& Case : Cases)
	{
		FTunerWeaponRecipe R = MakePlanRevolver();
		R.StatOverrides = Case.Stats;
		R.Combat = Case.Combat;
		ExpectReject(*this, Case.What, R, Case.Keyword);
	}
	return true;
}

#endif

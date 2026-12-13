#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponPlan.h"
#include "TunerWeaponValidate.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.6 S4: 생성 무기 검증기.
 * 실패 경로는 가짜 그래프(에셋 없음)로, 실제 경로는 Generated/Revolver(읽기만)로 확인한다.
 * 실패 테스트는 "실패한 규칙 집합"이 기대와 정확히 같은지 본다(사본 없음·로드 실패는 (1)에서만 실패).
 */
namespace LyraTunerWeaponValidateTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	static const TCHAR* Root = TEXT("/LyraTuner/Generated");

	const FTunerWeaponCopyTable& PistolTable()
	{
		return *LyraTuner::Weapon::FindCopyTable(TEXT("Pistol"));
	}

	FTunerWeaponGraphNode& Node(FTunerWeaponGraph& G, const TCHAR* Role)
	{
		return *G.Nodes.FindByPredicate([Role](const FTunerWeaponGraphNode& N) { return N.Role == FName(Role); });
	}

	FTunerWeaponGraphLink& Link(FTunerWeaponGraph& G, const TCHAR* From, const TCHAR* To)
	{
		return *G.Links.FindByPredicate([From, To](const FTunerWeaponGraphLink& L) { return L.FromRole == FName(From) && L.ToRole == FName(To); });
	}

	FTunerWeaponGraphStat& Stat(FTunerWeaponGraph& G, const FString& Id)
	{
		return *G.Stats.FindByPredicate([&Id](const FTunerWeaponGraphStat& S) { return S.StatId == FName(*Id); });
	}

	FString Source(const TCHAR* Role)
	{
		return PistolTable().Copies.FindByPredicate([Role](const FTunerWeaponCopySource& S) { return S.Role == FName(Role); })->SourcePackage;
	}

	/** 모든 규칙을 통과하는 가짜 그래프(권총 기반). */
	FTunerWeaponGraph MakeGoodGraph(const FString& Id = TEXT("Fake"))
	{
		const FTunerWeaponCopyTable& Table = PistolTable();
		FTunerWeaponGraph G;
		G.WeaponId = Id;
		G.BaseWeapon = Table.BaseWeapon;
		G.DestRoot = Root;
		G.bSourceControlAvailable = true;
		G.OtherFolders = { TEXT("Revolver") };
		G.ReservedIds = { TEXT("Pistol"), TEXT("Rifle"), TEXT("Shotgun") };
		const FString Folder = FString::Printf(TEXT("%s/%s"), Root, *Id);

		for (const FTunerWeaponCopySource& Copy : Table.Copies)
		{
			FTunerWeaponGraphNode& N = G.Nodes.AddDefaulted_GetRef();
			N.Role = Copy.Role;
			N.SourcePackage = Copy.SourcePackage;
			N.DestPackage = FString::Printf(TEXT("%s/%s"), *Folder,
				*FPackageName::GetShortName(Copy.SourcePackage).Replace(TEXT("Pistol"), *Id, ESearchCase::CaseSensitive));
			N.bDestExists = true;
			N.bDestLoaded = true;
			N.DestDependencies = { TEXT("/ShooterCore/Weapons/Pistol/B_Pistol") };
			G.FolderPackages.Add(N.DestPackage);
		}
		for (const FTunerWeaponChainLink& L : Table.Chain)
		{
			FTunerWeaponGraphLink& Out = G.Links.AddDefaulted_GetRef();
			Out.FromRole = L.FromRole;
			Out.PropertyPath = L.PropertyPath;
			Out.ToRole = L.ToRole;
			Out.TargetPackages = { Node(G, *L.ToRole.ToString()).DestPackage };
			Node(G, *L.FromRole.ToString()).DestDependencies.Add(Node(G, *L.ToRole.ToString()).DestPackage);
		}
		// 배열 안의 공유 항목(원본 재장전 GA)은 허용된다.
		Link(G, TEXT("AbilitySet"), TEXT("FireAbility")).TargetPackages.Add(TEXT("/ShooterCore/Weapons/GA_Weapon_ReloadMagazine"));

		auto AddStat = [&G, &Id](const TCHAR* Name, const TCHAR* Role, double Value, TOptional<double> Expected)
		{
			FTunerWeaponGraphStat& S = G.Stats.AddDefaulted_GetRef();
			S.StatId = FName(*FString::Printf(TEXT("%s.%s"), *Id, Name));
			S.Package = Node(G, Role).DestPackage;
			S.bRead = true;
			S.Value = Value;
			S.Expected = Expected;
		};
		AddStat(TEXT("Damage"), TEXT("DamageEffect"), 30.0, 30.0);
		AddStat(TEXT("MagazineSize"), TEXT("ItemDefinition"), 6.0, 6.0);
		AddStat(TEXT("AimingSpreadMultiplier"), TEXT("WeaponInstance"), 0.3, TOptional<double>());
		return G;
	}

	/** 사본 하나의 패키지 이름을 바꾸고, 그 이름을 쓰는 곳(링크·의존성·폴더·스탯)도 함께 바꾼다. */
	void RenameDest(FTunerWeaponGraph& G, const TCHAR* Role, const FString& NewPackage, bool bInFolder)
	{
		FTunerWeaponGraphNode& N = Node(G, Role);
		const FString Old = N.DestPackage;
		N.DestPackage = NewPackage;
		for (FTunerWeaponGraphLink& L : G.Links)
		{
			for (FString& T : L.TargetPackages) { if (T == Old) { T = NewPackage; } }
		}
		for (FTunerWeaponGraphNode& Other : G.Nodes)
		{
			for (FString& D : Other.DestDependencies) { if (D == Old) { D = NewPackage; } }
		}
		for (FTunerWeaponGraphStat& S : G.Stats) { if (S.Package == Old) { S.Package = NewPackage; } }
		G.FolderPackages.Remove(Old);
		if (bInFolder)
		{
			G.FolderPackages.Add(NewPackage);
		}
	}

	/** 실패한 규칙 집합이 Expected와 정확히 같은지 본다. */
	void ExpectFailed(FAutomationTestBase& Test, const TCHAR* What, const FTunerWeaponGraph& G, TSet<int32> Expected)
	{
		const FTunerWeaponValidation V = LyraTuner::Weapon::ValidateWeaponGraph(G, PistolTable());
		TSet<int32> Failed;
		for (const FTunerWeaponRuleResult& R : V.Rules)
		{
			if (!R.bPassed) { Failed.Add(R.Rule); }
		}
		const bool bSame = Failed.Num() == Expected.Num() && Failed.Includes(Expected);
		if (!bSame)
		{
			TArray<int32> F = Failed.Array();
			TArray<int32> X = Expected.Array();
			F.Sort();
			X.Sort();
			Test.AddError(FString::Printf(TEXT("%s: failed rules {%s}, expected {%s}\n%s"), What,
				*FString::JoinBy(F, TEXT(","), [](int32 I) { return FString::FromInt(I); }),
				*FString::JoinBy(X, TEXT(","), [](int32 I) { return FString::FromInt(I); }), *V.Markdown));
		}
		Test.TestEqual(FString::Printf(TEXT("%s: overall"), What), V.bPassed, Expected.IsEmpty());
		Test.TestEqual(FString::Printf(TEXT("%s: rule count"), What), V.Rules.Num(), 7);
	}

	int32 CountDirtyPackages()
	{
		int32 Count = 0;
		for (TObjectIterator<UPackage> It; It; ++It)
		{
			Count += It->IsDirty() ? 1 : 0;
		}
		return Count;
	}
}

namespace LyraTunerVT = LyraTunerWeaponValidateTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateGoodGraphTest, "LyraTuner.Weapon.Validate.GoodGraph", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateGoodGraphTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Pistol chain links"), LyraTunerVT::PistolTable().Chain.Num(), 5);
	LyraTunerVT::ExpectFailed(*this, TEXT("good graph"), LyraTunerVT::MakeGoodGraph(), {});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateMissingPackageTest, "LyraTuner.Weapon.Validate.MissingPackage", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateMissingPackageTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("DamageEffect")).bDestExists = false;
	LyraTunerVT::Node(G, TEXT("DamageEffect")).bDestLoaded = false;
	G.FolderPackages.Remove(LyraTunerVT::Node(G, TEXT("DamageEffect")).DestPackage);
	LyraTunerVT::ExpectFailed(*this, TEXT("GE copy missing"), G, { 1 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateLoadFailedTest, "LyraTuner.Weapon.Validate.LoadFailed", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateLoadFailedTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("EquipmentDefinition")).bDestLoaded = false;
	// 로드 실패 노드의 링크는 읽을 수 없다 -> (3)은 그 링크를 건너뛰어야 한다.
	LyraTunerVT::Link(G, TEXT("EquipmentDefinition"), TEXT("WeaponInstance")).ReadError = TEXT("no loaded asset");
	LyraTunerVT::ExpectFailed(*this, TEXT("WID load failed"), G, { 1 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateSourceRefLeftTest, "LyraTuner.Weapon.Validate.SourceRefLeft", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateSourceRefLeftTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("FireAbility")).DestDependencies.Add(LyraTunerVT::Source(TEXT("DamageEffect")));
	LyraTunerVT::ExpectFailed(*this, TEXT("GA depends on original GE"), G, { 2 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateChainBrokenTest, "LyraTuner.Weapon.Validate.ChainBroken", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateChainBrokenTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Link(G, TEXT("EquipmentDefinition"), TEXT("WeaponInstance")).TargetPackages = { LyraTunerVT::Source(TEXT("WeaponInstance")) };
	LyraTunerVT::ExpectFailed(*this, TEXT("WID.InstanceType -> original"), G, { 3 });

	FTunerWeaponGraph Empty = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Link(Empty, TEXT("ItemDefinition"), TEXT("EquipmentDefinition")).TargetPackages.Reset();
	LyraTunerVT::ExpectFailed(*this, TEXT("ID fragment has no equipment"), Empty, { 3 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateInheritedGETest, "LyraTuner.Weapon.Validate.InheritedGE", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateInheritedGETest::RunTest(const FString& Parameters)
{
	// 디스크 의존성은 깨끗한데(상속값이라 의존성에 안 나타남) CDO 실효값은 원본 GE: (3)만 잡아야 한다.
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("FireAbility")).DestDependencies.Remove(LyraTunerVT::Node(G, TEXT("DamageEffect")).DestPackage);
	LyraTunerVT::Link(G, TEXT("FireAbility"), TEXT("DamageEffect")).TargetPackages = { LyraTunerVT::Source(TEXT("DamageEffect")) };
	LyraTunerVT::ExpectFailed(*this, TEXT("GA CDO GE_Damage inherited original"), G, { 3 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateStatMismatchTest, "LyraTuner.Weapon.Validate.StatMismatch", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateStatMismatchTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Stat(G, TEXT("Fake.Damage")).Value = 25.0;
	LyraTunerVT::ExpectFailed(*this, TEXT("Damage 25 vs recipe 30"), G, { 4 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateStatReadErrorTest, "LyraTuner.Weapon.Validate.StatReadError", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateStatReadErrorTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Stat(G, TEXT("Fake.MagazineSize")).bRead = false;
	LyraTunerVT::Stat(G, TEXT("Fake.MagazineSize")).ReadError = TEXT("stat not registered");
	LyraTunerVT::ExpectFailed(*this, TEXT("stat unreadable"), G, { 4 });

	FTunerWeaponGraph NoStats = LyraTunerVT::MakeGoodGraph();
	NoStats.Stats.Reset();
	LyraTunerVT::ExpectFailed(*this, TEXT("no generated stats"), NoStats, { 4 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateStatOutOfRangeTest, "LyraTuner.Weapon.Validate.StatOutOfRange", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateStatOutOfRangeTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Stat(G, TEXT("Fake.AimingSpreadMultiplier")).Value = 9.0;
	LyraTunerVT::Stat(G, TEXT("Fake.AimingSpreadMultiplier")).RangeError = TEXT("above max");
	LyraTunerVT::ExpectFailed(*this, TEXT("no expected value, out of range"), G, { 4 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateSourceDirtyTest, "LyraTuner.Weapon.Validate.SourceDirty", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateSourceDirtyTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("DamageEffect")).bSourceDirty = true;
	LyraTunerVT::ExpectFailed(*this, TEXT("original GE dirty"), G, { 5 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateSourceOpenedTest, "LyraTuner.Weapon.Validate.SourceOpened", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateSourceOpenedTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::Node(G, TEXT("ItemDefinition")).bSourceOpened = true;
	LyraTunerVT::ExpectFailed(*this, TEXT("original ID checked out"), G, { 5 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateSccUnavailableTest, "LyraTuner.Weapon.Validate.SccUnavailable", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateSccUnavailableTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	G.bSourceControlAvailable = false;
	LyraTunerVT::ExpectFailed(*this, TEXT("revision control off"), G, { 5 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateDuplicateIdTest, "LyraTuner.Weapon.Validate.DuplicateId", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateDuplicateIdTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph Folder = LyraTunerVT::MakeGoodGraph();
	Folder.OtherFolders.Add(TEXT("fake"));
	LyraTunerVT::ExpectFailed(*this, TEXT("other folder same id (case)"), Folder, { 6 });

	FTunerWeaponGraph Reserved = LyraTunerVT::MakeGoodGraph();
	Reserved.ReservedIds.Add(TEXT("FAKE"));
	LyraTunerVT::ExpectFailed(*this, TEXT("same as existing weapon"), Reserved, { 6 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateBadIdFormatTest, "LyraTuner.Weapon.Validate.BadIdFormat", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateBadIdFormatTest::RunTest(const FString& Parameters)
{
	LyraTunerVT::ExpectFailed(*this, TEXT("id with underscore"), LyraTunerVT::MakeGoodGraph(TEXT("Fake_1")), { 6 });
	LyraTunerVT::ExpectFailed(*this, TEXT("id starts with digit"), LyraTunerVT::MakeGoodGraph(TEXT("9Fake")), { 6 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateWrongFolderTest, "LyraTuner.Weapon.Validate.WrongFolder", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateWrongFolderTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::RenameDest(G, TEXT("EquipmentDefinition"), FString::Printf(TEXT("%s/Other/WID_Fake"), LyraTunerVT::Root), /*bInFolder*/ false);
	LyraTunerVT::ExpectFailed(*this, TEXT("WID outside weapon folder"), G, { 6 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateWrongNameTest, "LyraTuner.Weapon.Validate.WrongName", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateWrongNameTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph Renamed = LyraTunerVT::MakeGoodGraph();
	LyraTunerVT::RenameDest(Renamed, TEXT("EquipmentDefinition"), FString::Printf(TEXT("%s/Fake/WID_Fake2"), LyraTunerVT::Root), /*bInFolder*/ true);
	LyraTunerVT::ExpectFailed(*this, TEXT("WID wrong name"), Renamed, { 6 });

	FTunerWeaponGraph Extra = LyraTunerVT::MakeGoodGraph();
	Extra.FolderPackages.Add(FString::Printf(TEXT("%s/Fake/M_Extra"), LyraTunerVT::Root));
	LyraTunerVT::ExpectFailed(*this, TEXT("extra asset in folder"), Extra, { 6 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateBrokenSetReportTest, "LyraTuner.Weapon.Validate.BrokenSetReport", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateBrokenSetReportTest::RunTest(const FString& Parameters)
{
	// 데모용 망가뜨린 세트: ID·WID만 복제(나머지 4개는 복제 안 함). WID는 원본 인스턴스·AbilitySet을 그대로 가리킨다.
	FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph(TEXT("Broken"));
	for (FTunerWeaponGraphNode& N : G.Nodes)
	{
		if (N.Role != FName(TEXT("ItemDefinition")) && N.Role != FName(TEXT("EquipmentDefinition")))
		{
			N.bDestExists = false;
			N.bDestLoaded = false;
			G.FolderPackages.Remove(N.DestPackage);
		}
	}
	FTunerWeaponGraphNode& WID = LyraTunerVT::Node(G, TEXT("EquipmentDefinition"));
	WID.DestDependencies = { LyraTunerVT::Source(TEXT("WeaponInstance")), LyraTunerVT::Source(TEXT("AbilitySet")), TEXT("/ShooterCore/Weapons/Pistol/B_Pistol") };
	LyraTunerVT::Link(G, TEXT("EquipmentDefinition"), TEXT("WeaponInstance")).TargetPackages = { LyraTunerVT::Source(TEXT("WeaponInstance")) };
	LyraTunerVT::Link(G, TEXT("EquipmentDefinition"), TEXT("AbilitySet")).TargetPackages = { LyraTunerVT::Source(TEXT("AbilitySet")) };
	LyraTunerVT::ExpectFailed(*this, TEXT("ID and WID only"), G, { 1, 2, 3 });

	const FTunerWeaponValidation V = LyraTuner::Weapon::ValidateWeaponGraph(G, LyraTunerVT::PistolTable());
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LyraTuner/Weapon/Validate_BrokenSet.md"));
	const FString Text = TEXT("<!-- LyraTuner v0.6 S4: 가짜 그래프(ID·WID만 복제)로 만든 검증기 실패 리포트. 에셋은 만들지 않음. -->\n\n") + V.Markdown;
	TestTrue(TEXT("report saved"), FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	AddInfo(FString::Printf(TEXT("Broken set report: %s"), *Path));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateUnknownWeaponTest, "LyraTuner.Weapon.Validate.UnknownWeapon", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateUnknownWeaponTest::RunTest(const FString& Parameters)
{
	TValueOrError<FTunerWeaponValidation, FString> V = LyraTuner::Weapon::ValidateWeapon(TEXT("NoSuchWeapon123"), {});
	if (TestTrue(TEXT("unknown weapon rejected"), V.HasError()))
	{
		TestTrue(TEXT("error mentions unknown"), V.GetError().Contains(TEXT("Unknown generated weapon")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateUnknownExpectedStatTest, "LyraTuner.Weapon.Validate.UnknownExpectedStat", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateUnknownExpectedStatTest::RunTest(const FString& Parameters)
{
	// 실제 Revolver(읽기만). 이 무기에 없는 스탯을 기대값으로 주면 오류.
	TValueOrError<FTunerWeaponValidation, FString> V = LyraTuner::Weapon::ValidateWeapon(TEXT("Revolver"), { { TEXT("Revolver.NoSuchStat"), 1.0 } });
	if (TestTrue(TEXT("unknown expected stat rejected"), V.HasError()))
	{
		TestTrue(TEXT("error mentions stat"), V.GetError().Contains(TEXT("NoSuchStat")));
	}
	TValueOrError<FTunerWeaponValidation, FString> Rifle = LyraTuner::Weapon::ValidateWeapon(TEXT("Revolver"), { { TEXT("Rifle.Damage"), 1.0 } });
	TestTrue(TEXT("other weapon's stat rejected"), Rifle.HasError());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateRevolverTest, "LyraTuner.Weapon.Validate.Revolver", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateRevolverTest::RunTest(const FString& Parameters)
{
	// 재시작 후 생성 무기 재등록(S3 미확인 경로)을 먼저 본다. 여기서 실패하면 검증기가 아니라 S3 문제.
	if (!TestTrue(TEXT("Revolver stats registered at startup (S3 RegisterGeneratedWeapons)"), FTunerStatRegistry::IsGenerated(TEXT("Revolver.Damage"))))
	{
		return false;
	}
	const int32 DirtyBefore = LyraTunerVT::CountDirtyPackages();
	// S3 레시피: Damage 30, AimingSpreadMultiplier 0.3, MagazineSize 6.
	const TArray<FTunerStatOverride> Recipe = { { TEXT("Pistol.Damage"), 30.0 }, { TEXT("Pistol.AimingSpreadMultiplier"), 0.3 }, { TEXT("Pistol.MagazineSize"), 6.0 } };
	for (const TArray<FTunerStatOverride>& Expected : { Recipe, TArray<FTunerStatOverride>() })
	{
		TValueOrError<FTunerWeaponValidation, FString> V = LyraTuner::Weapon::ValidateWeapon(TEXT("Revolver"), Expected);
		if (!TestTrue(TEXT("validate ran"), V.HasValue()))
		{
			AddError(V.GetError());
			continue;
		}
		AddInfo(V.GetValue().Markdown);
		TestTrue(FString::Printf(TEXT("Revolver passes all rules (%s)"), Expected.IsEmpty() ? TEXT("no recipe") : TEXT("recipe")), V.GetValue().bPassed);
		TestTrue(TEXT("base weapon is Pistol"), V.GetValue().BaseWeapon == FName(TEXT("Pistol")));
	}
	TestEqual(TEXT("dirty packages unchanged"), LyraTunerVT::CountDirtyPackages(), DirtyBefore);
	return true;
}

// --- v0.6 S6.5: 외형 사슬(B_ -> SK -> MI)과 색 ---

namespace LyraTunerWeaponValidateTest
{
	static const FLinearColor AppearanceTint(1.0f, 0.0f, 0.0f, 1.0f);

	FString AppearanceSource(const TCHAR* Role)
	{
		return PistolTable().AppearanceCopies.FindByPredicate([Role](const FTunerWeaponCopySource& S) { return S.Role == FName(Role); })->SourcePackage;
	}

	/** 외형까지 복제된, 모든 규칙을 통과하는 가짜 그래프. */
	FTunerWeaponGraph MakeAppearanceGraph(const FString& Id = TEXT("Fake"))
	{
		const FTunerWeaponCopyTable& Table = PistolTable();
		FTunerWeaponGraph G = MakeGoodGraph(Id);
		G.bHasAppearance = true;
		const FString Folder = FString::Printf(TEXT("%s/%s"), Root, *Id);
		// 외형을 복제하면 B_Pistol은 공유가 아니라 복제 대상 원본이다 -> 수치 사슬 노드의 공유 의존성에서 뺀다.
		for (FTunerWeaponGraphNode& N : G.Nodes)
		{
			N.DestDependencies.Remove(AppearanceSource(TEXT("WeaponActor")));
		}
		for (const FTunerWeaponCopySource& Copy : Table.AppearanceCopies)
		{
			FTunerWeaponGraphNode& N = G.Nodes.AddDefaulted_GetRef();
			N.Role = Copy.Role;
			N.SourcePackage = Copy.SourcePackage;
			N.DestPackage = FString::Printf(TEXT("%s/%s"), *Folder,
				*FPackageName::GetShortName(Copy.SourcePackage).Replace(TEXT("Pistol"), *Id, ESearchCase::CaseSensitive));
			N.bDestExists = true;
			N.bDestLoaded = true;
			N.DestDependencies = { TEXT("/Game/Weapons/B_Weapon") };
			G.FolderPackages.Add(N.DestPackage);
		}
		for (const FTunerWeaponChainLink& L : Table.AppearanceChain)
		{
			FTunerWeaponGraphLink& Out = G.Links.AddDefaulted_GetRef();
			Out.FromRole = L.FromRole;
			Out.PropertyPath = L.PropertyPath;
			Out.ToRole = L.ToRole;
			Out.TargetPackages = { Node(G, *L.ToRole.ToString()).DestPackage };
			Node(G, *L.FromRole.ToString()).DestDependencies.Add(Node(G, *L.ToRole.ToString()).DestPackage);
		}
		G.TintValue = AppearanceTint;
		G.ExpectedTint = AppearanceTint;
		return G;
	}

	/** From 사본의 외형 링크와 의존성이 To 사본 대신 원본을 가리키게 한다(AdvancedCopy 교체가 빠진 경우). */
	void PointToOriginal(FTunerWeaponGraph& G, const TCHAR* From, const TCHAR* To)
	{
		const FString Dest = Node(G, To).DestPackage;
		const FString Original = Node(G, To).SourcePackage;
		Link(G, From, To).TargetPackages = { Original };
		for (FString& D : Node(G, From).DestDependencies) { if (D == Dest) { D = Original; } }
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateGoodAppearanceTest, "LyraTuner.Weapon.Validate.GoodGraphAppearance", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateGoodAppearanceTest::RunTest(const FString& Parameters)
{
	LyraTunerVT::ExpectFailed(*this, TEXT("good appearance graph"), LyraTunerVT::MakeAppearanceGraph(), {});
	// 외형 없는 그래프에 색을 기대하면 (4)만 실패.
	FTunerWeaponGraph Shared = LyraTunerVT::MakeGoodGraph();
	Shared.ExpectedTint = LyraTunerVT::AppearanceTint;
	LyraTunerVT::ExpectFailed(*this, TEXT("tint expected without appearance"), Shared, { 4 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateAppearancePartialTest, "LyraTuner.Weapon.Validate.AppearancePartial", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateAppearancePartialTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	FTunerWeaponGraphNode& Mi = LyraTunerVT::Node(G, TEXT("Material"));
	Mi.bDestExists = false;
	Mi.bDestLoaded = false;
	G.FolderPackages.Remove(Mi.DestPackage);
	G.TintValue.Reset();
	LyraTunerVT::ExpectFailed(*this, TEXT("MI copy missing"), G, { 1 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateAppearanceWidTest, "LyraTuner.Weapon.Validate.AppearanceWidToSourceActor", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateAppearanceWidTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	LyraTunerVT::PointToOriginal(G, TEXT("EquipmentDefinition"), TEXT("WeaponActor"));
	LyraTunerVT::ExpectFailed(*this, TEXT("WID copy -> original B_Pistol"), G, { 2, 3 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateAppearanceMeshTest, "LyraTuner.Weapon.Validate.AppearanceActorToSourceMesh", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateAppearanceMeshTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	LyraTunerVT::PointToOriginal(G, TEXT("WeaponActor"), TEXT("Mesh"));
	LyraTunerVT::ExpectFailed(*this, TEXT("B_ copy -> original SK_Pistol"), G, { 2, 3 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateAppearanceMaterialTest, "LyraTuner.Weapon.Validate.AppearanceSourceRef", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateAppearanceMaterialTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	LyraTunerVT::PointToOriginal(G, TEXT("Mesh"), TEXT("Material"));
	LyraTunerVT::ExpectFailed(*this, TEXT("SK copy -> original MI"), G, { 2, 3 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateAppearanceDirtyTest, "LyraTuner.Weapon.Validate.AppearanceSourceDirty", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateAppearanceDirtyTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	LyraTunerVT::Node(G, TEXT("WeaponActor")).bSourceDirty = true;
	LyraTunerVT::ExpectFailed(*this, TEXT("B_Pistol dirty"), G, { 5 });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateTintMismatchTest, "LyraTuner.Weapon.Validate.TintMismatch", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateTintMismatchTest::RunTest(const FString& Parameters)
{
	FTunerWeaponGraph G = LyraTunerVT::MakeAppearanceGraph();
	G.TintValue = FLinearColor(0.0f, 1.0f, 0.0f, 1.0f);
	LyraTunerVT::ExpectFailed(*this, TEXT("tint mismatch"), G, { 4 });
	G.TintValue.Reset();
	LyraTunerVT::ExpectFailed(*this, TEXT("tint unreadable"), G, { 4 });
	return true;
}

// v0.7 S6 규칙 7: 전투 프로필 사본이 있으면 사본 무기 인스턴스 클래스를 가리켜야 한다.
namespace LyraTunerWeaponValidateTest
{
	/** 좋은 그래프에 전투 프로필 노드(CP_<Id>)를 붙인다. ClassPath = 프로필 WeaponInstanceClass. */
	void AddCombatNode(FTunerWeaponGraph& G, const FString& ClassPath)
	{
		const FTunerWeaponCopySource& Copy = PistolTable().CombatCopies[0];
		const FString Folder = FString::Printf(TEXT("%s/%s"), Root, *G.WeaponId);
		const FTunerWeaponGraphNode& Instance = Node(G, TEXT("WeaponInstance"));
		FTunerWeaponGraphNode& N = G.Nodes.AddDefaulted_GetRef();
		N.Role = Copy.Role;
		N.SourcePackage = Copy.SourcePackage;
		N.DestPackage = FString::Printf(TEXT("%s/CP_%s"), *Folder, *G.WeaponId);
		N.bDestExists = true;
		N.bDestLoaded = true;
		N.DestDependencies = { FPackageName::ObjectPathToPackageName(ClassPath) };
		G.FolderPackages.Add(N.DestPackage);
		G.bHasCombat = true;
		G.ExpectedCombatClassPath = FString::Printf(TEXT("%s.%s_C"), *Instance.DestPackage, *FPackageName::GetShortName(Instance.DestPackage));
		G.CombatClassPath = ClassPath;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerWeaponValidateCombatProfileTest, "LyraTuner.Weapon.Validate.CombatProfileClass", LyraTunerWeaponValidateTest::Flags)
bool FTunerWeaponValidateCombatProfileTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Pistol combat copies"), LyraTunerVT::PistolTable().CombatCopies.Num(), 1);
	{
		// 전투 프로필 없음 -> (7) 해당 없음(통과)
		LyraTunerVT::ExpectFailed(*this, TEXT("no combat"), LyraTunerVT::MakeGoodGraph(), {});
	}
	{
		FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
		const FTunerWeaponGraphNode& Instance = LyraTunerVT::Node(G, TEXT("WeaponInstance"));
		const FString Copy = FString::Printf(TEXT("%s.%s_C"), *Instance.DestPackage, *FPackageName::GetShortName(Instance.DestPackage));
		LyraTunerVT::AddCombatNode(G, Copy);
		LyraTunerVT::ExpectFailed(*this, TEXT("combat -> copy class"), G, {});
	}
	{
		// 실패 경로: 프로필이 원본 무기 인스턴스를 가리킴 -> (7) 실패. (2)도 원본 의존성으로 실패한다.
		FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
		const FString Original = LyraTunerVT::Source(TEXT("WeaponInstance"));
		LyraTunerVT::AddCombatNode(G, FString::Printf(TEXT("%s.%s_C"), *Original, *FPackageName::GetShortName(Original)));
		LyraTunerVT::ExpectFailed(*this, TEXT("combat -> original class"), G, { 2, 7 });
		const FTunerWeaponValidation V = LyraTuner::Weapon::ValidateWeaponGraph(G, LyraTunerVT::PistolTable());
		TestTrue(TEXT("rule 7 names original"), V.Markdown.Contains(TEXT("original weapon")));
	}
	{
		// 실패 경로: 비어 있음 -> (7)만 실패
		FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
		LyraTunerVT::AddCombatNode(G, FString());
		LyraTunerVT::Node(G, TEXT("CombatProfile")).DestDependencies.Reset();
		LyraTunerVT::ExpectFailed(*this, TEXT("combat -> none"), G, { 7 });
	}
	{
		// 프로필 사본 없음(노드는 있으나 파일 없음) -> (1)만 실패, (7)은 건너뜀
		FTunerWeaponGraph G = LyraTunerVT::MakeGoodGraph();
		LyraTunerVT::AddCombatNode(G, FString());
		FTunerWeaponGraphNode& N = LyraTunerVT::Node(G, TEXT("CombatProfile"));
		N.bDestExists = false;
		N.bDestLoaded = false;
		N.DestDependencies.Reset();
		G.FolderPackages.Remove(N.DestPackage);
		LyraTunerVT::ExpectFailed(*this, TEXT("combat copy missing"), G, { 1 });
	}
	return true;
}

#endif

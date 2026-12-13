#include "Misc/AutomationTest.h"
#include "Accessors/TunerMagazineAccessor.h"
#include "Editor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace TunerMagazineTestDetail
{
	const TCHAR* RifleMagazine = TEXT("Rifle.MagazineSize");

	/** Size·Ammo 두 태그가 모두 Expected인지. */
	bool BothTagsEqual(FAutomationTestBase& Test, const TCHAR* StatId, double Expected, const TCHAR* What)
	{
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
		if (!Desc)
		{
			Test.AddError(FString::Printf(TEXT("%s not registered"), StatId));
			return false;
		}
		TValueOrError<double, FString> Size = FTunerMagazineAccessor::ReadTag(*Desc, FTunerMagazineAccessor::MagazineSizeTag);
		TValueOrError<double, FString> Ammo = FTunerMagazineAccessor::ReadTag(*Desc, FTunerMagazineAccessor::MagazineAmmoTag);
		const bool bOk = Size.HasValue() && Ammo.HasValue() && Size.GetValue() == Expected && Ammo.GetValue() == Expected;
		Test.TestTrue(*FString::Printf(TEXT("%s: %s Size=Ammo=%g (Size %s, Ammo %s)"), What, StatId, Expected,
			Size.HasValue() ? *FString::SanitizeFloat(Size.GetValue()) : *Size.GetError(),
			Ammo.HasValue() ? *FString::SanitizeFloat(Ammo.GetValue()) : *Ammo.GetError()), bOk);
		return bOk;
	}
}

// 탄창 접근기: 읽기, Size·Ammo 함께 쓰기, 정수·범위 거부, BP 컴파일 후 유지, Undo. 저장하지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerMagazineAccessorTest, "LyraTuner.Accessor.Magazine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerMagazineAccessorTest::RunTest(const FString& Parameters)
{
	using namespace TunerMagazineTestDetail;

	// 등록·현재 값(12-04 MCP 확인: 라이플 30, 권총 12).
	const FTunerStatDesc* RifleDesc = FTunerStatRegistry::Find(RifleMagazine);
	if (!TestNotNull(TEXT("Rifle.MagazineSize registered"), RifleDesc))
	{
		return false;
	}
	TestTrue(TEXT("PostApply NewItemOnly"), RifleDesc->PostApply == ETunerPostApplyAction::NewItemOnly);
	TestTrue(TEXT("Accessor registered"), FTunerStatRegistry::FindAccessor(FTunerMagazineAccessor::TypeName).IsValid());
	BothTagsEqual(*this, RifleMagazine, 30.0, TEXT("Initial"));
	BothTagsEqual(*this, TEXT("Pistol.MagazineSize"), 12.0, TEXT("Initial"));

	{
		FScopedStatRestore Restore(RifleMagazine);
		if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()))
		{
			return false;
		}

		// 쓰기 → Undo.
		TValueOrError<void, FString> Write = LyraTuner::WriteStatInMemory(RifleMagazine, 31.0);
		if (Write.HasError())
		{
			AddError(Write.GetError());
			return false;
		}
		BothTagsEqual(*this, RifleMagazine, 31.0, TEXT("After write"));
		TestTrue(TEXT("Non-integer rejected"), LyraTuner::WriteStatInMemory(RifleMagazine, 31.5).HasError());
		TestTrue(TEXT("Out of range rejected"), LyraTuner::WriteStatInMemory(RifleMagazine, 80.0).HasError());
		BothTagsEqual(*this, RifleMagazine, 31.0, TEXT("After rejected writes"));

		TestTrue(TEXT("UndoTransaction succeeded"), GEditor->UndoTransaction());
		BothTagsEqual(*this, RifleMagazine, 30.0, TEXT("After undo"));

		// 쓰기 → BP 컴파일: 저장 경로(CheckOutAndSave)가 Dirty BP를 컴파일하므로 서브오브젝트 값이 살아남아야 한다.
		Write = LyraTuner::WriteStatInMemory(RifleMagazine, 32.0);
		if (Write.HasError())
		{
			AddError(Write.GetError());
			return false;
		}
		UBlueprint* Blueprint = Restore.GetBlueprint();
		if (TestNotNull(TEXT("ID_Rifle blueprint"), Blueprint))
		{
			TestEqual(TEXT("BP dirty after write"), static_cast<int32>(Blueprint->Status), static_cast<int32>(BS_Dirty));
			FKismetEditorUtilities::CompileBlueprint(Blueprint);
			TestTrue(TEXT("BP compiled without error"), Blueprint->Status != BS_Error);
			BothTagsEqual(*this, RifleMagazine, 32.0, TEXT("After compile"));
		}
	}

	BothTagsEqual(*this, RifleMagazine, 30.0, TEXT("Restored"));
	return true;
}

#endif

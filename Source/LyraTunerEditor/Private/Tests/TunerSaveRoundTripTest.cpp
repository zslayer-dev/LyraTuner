#include "Misc/AutomationTest.h"
#include "Engine/Blueprint.h"
#include "TunerChangeOps.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * 수동 전용: 라이플 에셋을 실제로 체크아웃·저장한다. 이름이 "LyraTuner."로 시작하지 않아 일반 테스트 실행에 포함되지 않는다.
 * 0.7 적용·저장 → 되돌리기 변경안 적용·저장 → 원래 값 확인. 끝난 뒤 에셋 체크아웃은 사용자가 Revert한다.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSaveRoundTripTest, "LyraTunerManual.SaveRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerSaveRoundTripTest::RunTest(const FString& Parameters)
{
	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));
	TValueOrError<double, FString> Original = LyraTuner::ReadStat(RifleId);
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

	TValueOrError<FTunerChangeProposal, FString> Change = LyraTuner::ProposeChange(RifleId, 0.7, TEXT("SaveRoundTrip"));
	if (Change.HasError())
	{
		AddError(Change.GetError());
		return false;
	}
	if (!ApplyAndSave(Change.GetValue().Id, TEXT("Change")))
	{
		return false;
	}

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

	TValueOrError<double, FString> Final = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Back to original"), !Final.HasError() && FMath::IsNearlyEqual(Final.GetValue(), Original.GetValue(), 1e-6));
	return true;
}

#endif

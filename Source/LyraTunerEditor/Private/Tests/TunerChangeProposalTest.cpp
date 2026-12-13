#include "Misc/AutomationTest.h"
#include "TunerChangeOps.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerChangeProposalTest, "LyraTuner.Proposal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

/** Propose → Apply → Verify 흐름과 거부 조건. 라이플 값은 메모리에서만 바뀌고 끝나면 복원된다. */
bool FTunerChangeProposalTest::RunTest(const FString& Parameters)
{
	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));
	FScopedStatRestore Restore(RifleId);
	if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()))
	{
		return false;
	}
	const double Original = Restore.GetOriginalValue();

	// 거부되는 제안.
	TestTrue(TEXT("Out of range proposal rejected"), LyraTuner::ProposeChange(RifleId, 1.5, TEXT("")).HasError());
	TestTrue(TEXT("Same value proposal rejected"), LyraTuner::ProposeChange(RifleId, Original, TEXT("")).HasError());
	TestTrue(TEXT("Unknown stat rejected"), LyraTuner::ProposeChange(TEXT("No.Such.Stat"), 0.5, TEXT("")).HasError());

	// A(0.7)와 B(0.8)를 같은 시점 값 기준으로 만든다.
	TValueOrError<FTunerChangeProposal, FString> A = LyraTuner::ProposeChange(RifleId, 0.7, TEXT("test A"));
	TValueOrError<FTunerChangeProposal, FString> B = LyraTuner::ProposeChange(RifleId, 0.8, TEXT("test B"));
	if (!TestFalse(TEXT("Propose A"), A.HasError()) || !TestFalse(TEXT("Propose B"), B.HasError()))
	{
		return false;
	}
	TestTrue(TEXT("A is Proposed"), A.GetValue().State == ETunerProposalState::Proposed);
	TestEqual(TEXT("A OldValue"), A.GetValue().OldValue, Original, 1e-6);

	// 제안만으로는 값이 바뀌지 않는다.
	TValueOrError<double, FString> BeforeApply = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Propose does not write"), !BeforeApply.HasError() && FMath::IsNearlyEqual(BeforeApply.GetValue(), Original, 1e-6));

	// A 적용 → 확인.
	TValueOrError<FTunerChangeProposal, FString> AppliedA = LyraTuner::ApplyChange(A.GetValue().Id);
	if (!TestFalse(TEXT("Apply A"), AppliedA.HasError()))
	{
		AddError(AppliedA.GetError());
		return false;
	}
	TestTrue(TEXT("A is Applied"), AppliedA.GetValue().State == ETunerProposalState::Applied);

	TValueOrError<FTunerVerifyResult, FString> VerifyA = LyraTuner::VerifyChange(A.GetValue().Id);
	TestTrue(TEXT("Verify A matches"), !VerifyA.HasError() && VerifyA.GetValue().bMatches);

	// 같은 변경안 재적용 거부.
	TestTrue(TEXT("Re-apply rejected"), LyraTuner::ApplyChange(A.GetValue().Id).HasError());

	// B는 OldValue가 낡았으므로 거부되고 Failed가 된다. 값은 A 그대로.
	TestTrue(TEXT("Stale B rejected"), LyraTuner::ApplyChange(B.GetValue().Id).HasError());
	TOptional<FTunerChangeProposal> StoredB = LyraTuner::FindProposal(B.GetValue().Id);
	TestTrue(TEXT("B is Failed"), StoredB.IsSet() && StoredB->State == ETunerProposalState::Failed);
	TValueOrError<double, FString> AfterB = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Value still A"), !AfterB.HasError() && FMath::IsNearlyEqual(AfterB.GetValue(), 0.7, 1e-6));

	// 되돌리기: 뒤집은 변경안을 만들어 같은 경로로 적용.
	TestTrue(TEXT("Revert of failed proposal rejected"), LyraTuner::MakeRevertProposal(B.GetValue().Id).HasError());
	TValueOrError<FTunerChangeProposal, FString> RevertA = LyraTuner::MakeRevertProposal(A.GetValue().Id);
	if (!TestFalse(TEXT("Make revert of A"), RevertA.HasError()))
	{
		AddError(RevertA.GetError());
		return false;
	}
	TestEqual(TEXT("Revert OldValue = A NewValue"), RevertA.GetValue().OldValue, 0.7, 1e-6);
	TestEqual(TEXT("Revert NewValue = A OldValue"), RevertA.GetValue().NewValue, Original, 1e-6);
	TestTrue(TEXT("Revert links to A"), RevertA.GetValue().RevertOf == A.GetValue().Id);
	TestTrue(TEXT("Revert reason is readable"),
		RevertA.GetValue().Reason.StartsWith(TEXT("되돌리기: test A")) && RevertA.GetValue().Reason.Contains(TEXT("0.70")));
	TestFalse(TEXT("Apply revert"), LyraTuner::ApplyChange(RevertA.GetValue().Id).HasError());
	TValueOrError<double, FString> AfterRevert = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Value back to original"), !AfterRevert.HasError() && FMath::IsNearlyEqual(AfterRevert.GetValue(), Original, 1e-6));

	// 이미 되돌린 뒤 A를 다시 되돌리려 하면 현재 값이 A NewValue가 아니므로 거부.
	TestTrue(TEXT("Second revert of A rejected"), LyraTuner::MakeRevertProposal(A.GetValue().Id).HasError());

	// CheckOutAndSave는 Applied 상태가 아니면 거부(저장까지 가지 않는 경로만 검사).
	TestTrue(TEXT("Save of failed proposal rejected"), LyraTuner::CheckOutAndSave(B.GetValue().Id).HasError());

	// 없는 변경안.
	TestTrue(TEXT("Unknown proposal apply"), LyraTuner::ApplyChange(FGuid::NewGuid()).HasError());
	TestTrue(TEXT("Unknown proposal verify"), LyraTuner::VerifyChange(FGuid::NewGuid()).HasError());

	return true;
}

#endif

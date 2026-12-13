#include "Misc/AutomationTest.h"
#include "TunerApproval.h"
#include "TunerChangeOps.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerApprovalTest, "LyraTuner.Approval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

/** 거부 경로와 승인 전 거부 조건. 승인 경로는 에셋 저장까지 가므로 MCP 수동 확인으로 대신한다. */
bool FTunerApprovalTest::RunTest(const FString& Parameters)
{
	const FName RifleId(TEXT("Rifle.AimingSpreadMultiplier"));
	FScopedStatRestore Restore(RifleId);
	if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()))
	{
		return false;
	}
	const double Original = Restore.GetOriginalValue();

	int32 ApproverCalls = 0;
	auto Reject = [&ApproverCalls](const FTunerChangeProposal&, const FTunerStatDesc&) { ++ApproverCalls; return false; };

	// 거부하면 Rejected, 값은 그대로.
	TValueOrError<FTunerChangeProposal, FString> P = LyraTuner::ProposeChange(RifleId, 0.7, TEXT("approval test"));
	if (!TestFalse(TEXT("Propose"), P.HasError()))
	{
		return false;
	}
	TestTrue(TEXT("Rejected returns error"), LyraTuner::ApproveAndApply(P.GetValue().Id, Reject).HasError());
	TestEqual(TEXT("Approver asked once"), ApproverCalls, 1);
	TOptional<FTunerChangeProposal> Stored = LyraTuner::FindProposal(P.GetValue().Id);
	TestTrue(TEXT("State Rejected"), Stored.IsSet() && Stored->State == ETunerProposalState::Rejected);
	TValueOrError<double, FString> After = LyraTuner::ReadStat(RifleId);
	TestTrue(TEXT("Value unchanged"), !After.HasError() && FMath::IsNearlyEqual(After.GetValue(), Original, 1e-6));

	// Proposed가 아닌 변경안은 승인자에게 묻지도 않고 거부.
	TestTrue(TEXT("Rejected proposal cannot be approved"), LyraTuner::ApproveAndApply(P.GetValue().Id, Reject).HasError());
	TestTrue(TEXT("Unknown proposal"), LyraTuner::ApproveAndApply(FGuid::NewGuid(), Reject).HasError());
	TestEqual(TEXT("Approver not asked again"), ApproverCalls, 1);

	// 거부된 변경안은 되돌리기 대상도 아니다.
	TestTrue(TEXT("Cannot revert rejected"), LyraTuner::MakeRevertProposal(P.GetValue().Id).HasError());

	// GetAllStats.
	TValueOrError<TArray<FTunerStatValue>, FString> All = LyraTuner::GetAllStats();
	TestTrue(TEXT("GetAllStats has rifle"), !All.HasError() && All.GetValue().ContainsByPredicate(
		[&RifleId, Original](const FTunerStatValue& V) { return V.Stat.StatId == RifleId && FMath::IsNearlyEqual(V.CurrentValue, Original, 1e-6); }));

	return true;
}

#endif

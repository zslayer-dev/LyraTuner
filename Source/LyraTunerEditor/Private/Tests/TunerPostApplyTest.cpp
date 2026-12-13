#include "Misc/AutomationTest.h"
#include "TunerChangeOps.h"
#include "TunerSpreadReport.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "TunerTargetSearch.h"

#if WITH_DEV_AUTOMATION_TESTS

// 적용 후 조치 표시: 모든 스탯의 문구, 변경안 필드, 목표 탐색 마크다운. 값은 바꾸지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerPostApplyTest, "LyraTuner.PostApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerPostApplyTest::RunTest(const FString& Parameters)
{
	for (const FTunerStatDesc& Desc : FTunerStatRegistry::GetAll())
	{
		TestFalse(*FString::Printf(TEXT("%s note not empty"), *Desc.StatId.ToString()),
			LyraTuner::DescribePostApply(Desc.PostApply).IsEmpty());
	}

	struct FCase { const TCHAR* StatId; double NewValue; ETunerPostApplyAction Expected; };
	const FCase Cases[] =
	{
		{ TEXT("Rifle.MagazineSize"), 31.0, ETunerPostApplyAction::NewItemOnly },
		{ TEXT("Rifle.Damage"), 13.0, ETunerPostApplyAction::None },
		{ TEXT("Rifle.AimingSpreadMultiplier"), 0.6, ETunerPostApplyAction::ReEquipWeapon },
	};
	for (const FCase& Case : Cases)
	{
		TValueOrError<FTunerChangeProposal, FString> Proposal = LyraTuner::ProposeChange(Case.StatId, Case.NewValue, TEXT("PostApply test"));
		if (Proposal.HasError())
		{
			AddError(FString::Printf(TEXT("%s: %s"), Case.StatId, *Proposal.GetError()));
			continue;
		}
		const FTunerChangeProposal& P = Proposal.GetValue();
		TestTrue(*FString::Printf(TEXT("%s PostApply"), Case.StatId), P.PostApply == Case.Expected);
		TestEqual(*FString::Printf(TEXT("%s note"), Case.StatId), P.PostApplyNote, LyraTuner::DescribePostApply(Case.Expected));
		TestTrue(*FString::Printf(TEXT("%s rejected (cleanup)"), Case.StatId), LyraTuner::RejectChange(P.Id).HasValue());
	}

	// 목표 탐색 마크다운에 적용 후 조치 줄.
	FTunerTargetSpec Spec;
	Spec.Metric = ETunerSpreadMetric::RecoveryTime;
	Spec.Compare = ETunerCompare::LessEqual;
	Spec.Target = 1.0;
	TValueOrError<FTunerSearchResult, FString> Search = LyraTuner::Search::SearchStatForTarget(TEXT("Rifle.CoolDownPerSecond"), Spec);
	if (TestFalse(TEXT("Search ok"), Search.HasError()))
	{
		const FString Markdown = LyraTuner::Report::FormatSearchMarkdown(Search.GetValue(), Spec);
		const FString Expected = FString::Printf(TEXT("적용 후 조치: %s"), *LyraTuner::DescribePostApply(ETunerPostApplyAction::ReEquipWeapon));
		TestTrue(TEXT("Markdown has post-apply line"), Markdown.Contains(Expected));
	}
	else
	{
		AddError(Search.GetError());
	}
	return true;
}

#endif

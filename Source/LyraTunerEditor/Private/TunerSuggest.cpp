#include "TunerSuggest.h"

#include "TunerChangeOps.h"
#include "TunerGrounding.h"
#include "TunerSpreadReport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerSuggest)

DEFINE_LOG_CATEGORY_STATIC(LogLyraTuner, Log, All);

TValueOrError<FTunerSimReport, FString> LyraTuner::Suggest::SimulateWeapon(FName WeaponId, const FTunerFireScenario& Scenario)
{
	const TArray<FName> Supported = LyraTuner::Spread::GetSupportedWeapons();
	if (!Supported.Contains(WeaponId))
	{
		TArray<FString> Names;
		for (const FName& Id : Supported)
		{
			Names.Add(Id.ToString());
		}
		return MakeError(FString::Printf(TEXT("Unsupported weapon: %s (supported: %s)"), *WeaponId.ToString(), *FString::Join(Names, TEXT(", "))));
	}

	TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(WeaponId);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}

	FTunerSimReport Report;
	Report.WeaponId = WeaponId;
	Report.Result = LyraTuner::Spread::Simulate(Params.GetValue(), Scenario);
	Report.Markdown = LyraTuner::Report::FormatSimMarkdown(WeaponId, Scenario, Report.Result);
	UE_LOG(LogLyraTuner, Log, TEXT("SimulateSpread\n%s"), *Report.Markdown);
	return MakeValue(MoveTemp(Report));
}

TValueOrError<FTunerSuggestion, FString> LyraTuner::Suggest::SuggestForTarget(FName StatId, const FTunerTargetSpec& Spec, const FString& Reason,
	const TArray<FString>& SourceIds)
{
	// 없는 출처는 탐색 전에 거부한다(이미 충족·도달 불가로 변경안을 만들지 않는 경우에도).
	TValueOrError<TArray<FTunerSourceRef>, FString> Sources = LyraTuner::Grounding::ResolveSources(SourceIds);
	if (Sources.HasError())
	{
		return MakeError(Sources.StealError());
	}

	TValueOrError<FTunerSearchResult, FString> Search = LyraTuner::Search::SearchStatForTarget(StatId, Spec);
	if (Search.HasError())
	{
		return MakeError(Search.StealError());
	}

	FTunerSuggestion Suggestion;
	Suggestion.Search = Search.StealValue();
	Suggestion.Markdown = LyraTuner::Report::FormatSearchMarkdown(Suggestion.Search, Spec);

	// 목표를 만족하는 새 값을 찾았을 때만 변경안을 만든다.
	if (Suggestion.Search.bFound && !Suggestion.Search.bAlreadySatisfied)
	{
		const FString Summary = LyraTuner::Report::SummarizeSearch(Suggestion.Search, Spec);
		const FString FullReason = Reason.IsEmpty() ? Summary : FString::Printf(TEXT("%s\n%s"), *Reason, *Summary);
		TValueOrError<FTunerChangeProposal, FString> Proposal =
			LyraTuner::ProposeChange(StatId, Suggestion.Search.CandidateValue, FullReason, SourceIds);
		if (Proposal.HasError())
		{
			return MakeError(Proposal.StealError());
		}
		Suggestion.Proposal = Proposal.StealValue();
		Suggestion.bProposed = true;
		Suggestion.Markdown += TEXT("\n") + Suggestion.Proposal.Grounding;
	}

	UE_LOG(LogLyraTuner, Log, TEXT("SuggestForTarget%s\n%s"),
		Suggestion.bProposed ? *FString::Printf(TEXT(" (Proposal %s)"), *Suggestion.Proposal.Id.ToString()) : TEXT(""),
		*Suggestion.Markdown);
	return MakeValue(MoveTemp(Suggestion));
}

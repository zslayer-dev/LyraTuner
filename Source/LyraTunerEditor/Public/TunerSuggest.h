#pragma once

#include "CoreMinimal.h"
#include "TunerChangeProposal.h"
#include "TunerTargetSearch.h"
#include "TunerSuggest.generated.h"

/** 무기 하나를 시뮬레이션한 결과와 표. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSimReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName WeaponId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerSpreadSimResult Result;

	/** 발별 표·회복 시간·가정 목록(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 목표 수치 → 후보 값 → 변경안. 에셋은 바꾸지 않는다(적용은 ApplyChange 승인 뒤). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSuggestion
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerSearchResult Search;

	/** 변경 전/후/목표 표(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;

	/** 변경안을 만들었는지. 이미 충족·도달 불가면 false. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bProposed = false;

	/** bProposed일 때만 유효. ApplyChange에 Proposal.Id를 넘긴다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerChangeProposal Proposal;
};

namespace LyraTuner::Suggest
{
	/** 무기 값을 읽어(에셋 읽기만) 시뮬레이션하고 표를 만든다. 표는 Output Log에도 남긴다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerSimReport, FString> SimulateWeapon(FName WeaponId, const FTunerFireScenario& Scenario);

	/**
	 * 스탯 하나로 목표를 맞추는 값을 찾고, 찾았으면 변경안(Proposed)을 만든다.
	 * 변경안 이유 = Reason + 결과 한 줄 요약(승인 대화상자에 표시). 이미 충족·도달 불가면 표만 돌려준다.
	 * SourceIds는 탐색 전에 검사한다(없는 id면 실패). 변경안을 만들면 표 끝에 근거·제원 표 검사를 붙인다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerSuggestion, FString> SuggestForTarget(FName StatId, const FTunerTargetSpec& Spec, const FString& Reason,
		const TArray<FString>& SourceIds = TArray<FString>());
}

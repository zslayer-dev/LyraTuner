#pragma once

#include "CoreMinimal.h"
#include "TunerTargetSearch.h"

/** 시뮬레이션·탐색 결과를 사람이 읽는 마크다운 표로 만든다. 순수 문자열 변환이며 에셋을 건드리지 않는다. */
namespace LyraTuner::Report
{
	/** 사격 조건 한 줄 요약. 예: "10발, 조준·정지, 시작 heat Cold". */
	LYRATUNEREDITOR_API FString DescribeScenario(const FTunerFireScenario& Scenario);

	/** 목표 한 줄 요약. 예: "10발째 퍼짐 ≤ 2.500°". */
	LYRATUNEREDITOR_API FString DescribeTarget(const FTunerTargetSpec& Spec);

	/** 발별 시각·heat·기본 각도·배율·최종 각도 표와 회복 시간, 발사 간격, 가정 목록. */
	LYRATUNEREDITOR_API FString FormatSimMarkdown(FName WeaponId, const FTunerFireScenario& Scenario, const FTunerSpreadSimResult& Result);

	/** 변경 전/후/목표/통과 지표 표, 발별 최종 각도 비교 표, 가정 목록. */
	LYRATUNEREDITOR_API FString FormatSearchMarkdown(const FTunerSearchResult& Result, const FTunerTargetSpec& Spec);

	/** 승인 대화상자에 넣을 한 줄 요약. 예: "10발째 퍼짐 3.107° → 2.486° (목표 ≤ 2.500°, 시뮬레이터 기준)". */
	LYRATUNEREDITOR_API FString SummarizeSearch(const FTunerSearchResult& Result, const FTunerTargetSpec& Spec);
}

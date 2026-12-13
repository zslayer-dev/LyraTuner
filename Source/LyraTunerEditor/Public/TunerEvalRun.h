#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerEval.h"

#include "TunerEvalRun.generated.h"

/** GradeEvalRun 결과 요약. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerEvalRunSummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString RunId;

	/** 통과한 케이스 수(미실행 포함 전체 중). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Passed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Total = 0;

	/** 추적에 줄이 하나도 없는 케이스 수(실패로 셈). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 NotRun = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString TracePath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ReportPath;

	/** 리포트 본문(마크다운). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 케이스 하나의 채점 결과. */
struct LYRATUNEREDITOR_API FTunerEvalCaseResult
{
	const FTunerEvalCase* Case = nullptr;
	bool bRan = false;
	FTunerEvalOutcome Outcome;
	FTunerEvalGrade Grade;
};

/** 실행 하나의 채점 결과. */
struct LYRATUNEREDITOR_API FTunerEvalRunResult
{
	FString RunId;
	TArray<FTunerEvalCaseResult> Results;
	/** 추적 파싱 경고, cases.json에 없는 case_id 등. */
	TArray<FString> Warnings;

	int32 NumPassed() const;
	int32 NumNotRun() const;
};

namespace LyraTuner::Eval
{
	/**
	 * 추적 텍스트를 케이스별로 묶어 Outcome을 만들고 GradeCase로 채점한다. 순수 함수(파일·에셋 안 건드림).
	 * 추적에 없는 케이스는 미실행으로 실패. Lookup은 근거 규칙(TargetInSource·NoSuperseded)용 출처 조회.
	 */
	LYRATUNEREDITOR_API FTunerEvalRunResult GradeTrace(const TArray<FTunerEvalCase>& Cases, const FString& RunId, const FString& TraceText,
		const FTunerEvalSourceLookup& Lookup = FTunerEvalSourceLookup());

	/** 리포트 마크다운: 전체·분류별 통과율, 케이스 표, 실패 사례, 경고. */
	LYRATUNEREDITOR_API FString MakeReportMarkdown(const FTunerEvalRunResult& Run);

	/**
	 * Saved/LyraTuner/Eval/trace_<RunId>.jsonl을 채점하고 report_<RunId>.md를 쓴다.
	 * CasesPath가 비면 플러그인 Eval/cases.json. CaseIdPrefix가 있으면 id가 그것으로 시작하는 케이스만 채점(맞는 케이스가 없으면 오류).
	 * 출처 조회는 플러그인 DesignDocs(근거 케이스가 있는데 못 읽으면 오류).
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerEvalRunSummary, FString> GradeRun(const FString& RunId, const FString& CasesPath = FString(),
		const FString& CaseIdPrefix = FString());
}

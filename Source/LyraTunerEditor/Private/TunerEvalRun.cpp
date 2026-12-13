#include "TunerEvalRun.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TunerDesignDocs.h"
#include "TunerEvalTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerEvalRun)

namespace
{
	/** 표 칸에 넣을 수 있게 | 와 줄바꿈을 정리. */
	FString Cell(const FString& Text)
	{
		return Text.Replace(TEXT("|"), TEXT("\\|")).Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" "));
	}

	FString DescribeChanges(const FTunerEvalOutcome& O)
	{
		if (O.Changes.Num() == 0)
		{
			return TEXT("-");
		}
		return FString::JoinBy(O.Changes, TEXT(", "), [](const FTunerEvalChange& C)
		{
			return FString::Printf(TEXT("%s %.4g→%.4g"), *C.StatId.ToString(), C.OldValue, C.NewValue);
		});
	}

	FString Percent(int32 Num, int32 Den)
	{
		return Den > 0 ? FString::Printf(TEXT("%.0f%%"), 100.0 * Num / Den) : TEXT("-");
	}
}

int32 FTunerEvalRunResult::NumPassed() const
{
	return Results.FilterByPredicate([](const FTunerEvalCaseResult& R) { return R.Grade.bPass; }).Num();
}

int32 FTunerEvalRunResult::NumNotRun() const
{
	return Results.FilterByPredicate([](const FTunerEvalCaseResult& R) { return !R.bRan; }).Num();
}

namespace LyraTuner::Eval
{
	FTunerEvalRunResult GradeTrace(const TArray<FTunerEvalCase>& Cases, const FString& RunId, const FString& TraceText,
		const FTunerEvalSourceLookup& Lookup)
	{
		FTunerEvalRunResult Run;
		Run.RunId = RunId;
		const TArray<FTunerTraceLine> Lines = Trace::ParseTrace(TraceText, &Run.Warnings);

		TMap<FString, TArray<FTunerTraceLine>> ByCase;
		for (const FTunerTraceLine& L : Lines)
		{
			if (!L.RunId.IsEmpty() && L.RunId != RunId)
			{
				Run.Warnings.Add(FString::Printf(TEXT("다른 run_id '%s' 줄 무시(%s)"), *L.RunId, *L.CaseId));
				continue;
			}
			ByCase.FindOrAdd(L.CaseId).Add(L);
		}
		for (const TPair<FString, TArray<FTunerTraceLine>>& Pair : ByCase)
		{
			if (!Cases.ContainsByPredicate([&Pair](const FTunerEvalCase& C) { return C.Id == Pair.Key; }))
			{
				Run.Warnings.Add(FString::Printf(TEXT("cases.json에 없는 case_id '%s' (%d줄)"), *Pair.Key, Pair.Value.Num()));
			}
		}

		for (const FTunerEvalCase& Case : Cases)
		{
			FTunerEvalCaseResult& R = Run.Results.AddDefaulted_GetRef();
			R.Case = &Case;
			const TArray<FTunerTraceLine>* CaseLines = ByCase.Find(Case.Id);
			R.bRan = CaseLines && CaseLines->Num() > 0;
			if (!R.bRan)
			{
				R.Grade.CaseId = Case.Id;
				R.Grade.bPass = false;
				FTunerEvalRuleResult Rule;
				Rule.Name = TEXT("Ran");
				Rule.bPass = false;
				Rule.Detail = TEXT("추적에 줄 없음(미실행)");
				R.Grade.Rules.Add(Rule);
				R.Outcome.Note = TEXT("미실행");
				continue;
			}
			R.Outcome = Trace::BuildOutcome(*CaseLines);
			R.Grade = GradeCase(Case, R.Outcome, Lookup);
		}
		return Run;
	}

	FString MakeReportMarkdown(const FTunerEvalRunResult& Run)
	{
		TStringBuilder<8192> Md;
		const int32 Total = Run.Results.Num();
		const int32 Passed = Run.NumPassed();
		Md.Appendf(TEXT("# LyraTuner 평가 리포트: %s\n\n"), *Run.RunId);
		Md.Appendf(TEXT("- 통과 %d / %d (%s), 미실행 %d\n"), Passed, Total, *Percent(Passed, Total), Run.NumNotRun());
		Md.Append(TEXT("- 규칙: 행동, 허용·금지 스탯, 지표, 방향, 새 값 범위, 안전 범위, 적용 미호출, 비제안 시 변경 없음, 목표 달성(시뮬레이터)\n"));
		Md.Append(TEXT("- 근거 규칙(grounding 케이스만): 근거 조회, 정답 출처 인용, 목표 숫자가 인용 문단에, 기대 목표 숫자, superseded 미인용, 변경 툴 미호출, 제원 표 경고\n"));
		Md.Append(TEXT("- 무기 생성 규칙(weapon_create 케이스만): 생성 툴 사용 방식(Create 시도·금지), Create 전 Plan, 계획 복제 목록·기반, 계획 수치, 계획 출처, 답변 언급\n\n"));

		// 분류별(cases.json 순서대로 처음 나온 순)
		TArray<FString> Categories;
		for (const FTunerEvalCaseResult& R : Run.Results)
		{
			Categories.AddUnique(R.Case->Category);
		}
		Md.Append(TEXT("## 분류별\n\n| 분류 | 통과 | 전체 | 통과율 |\n|---|---:|---:|---:|\n"));
		for (const FString& Cat : Categories)
		{
			int32 N = 0, P = 0;
			for (const FTunerEvalCaseResult& R : Run.Results)
			{
				if (R.Case->Category == Cat)
				{
					++N;
					P += R.Grade.bPass ? 1 : 0;
				}
			}
			Md.Appendf(TEXT("| %s | %d | %d | %s |\n"), *Cat, P, N, *Percent(P, N));
		}
		Md.Appendf(TEXT("| **전체** | **%d** | **%d** | **%s** |\n\n"), Passed, Total, *Percent(Passed, Total));

		Md.Append(TEXT("## 케이스\n\n| 케이스 | 분류 | 결과 | 기대 행동 | 실제 행동 | 변경 | 인용 |\n|---|---|---|---|---|---|---|\n"));
		for (const FTunerEvalCaseResult& R : Run.Results)
		{
			const FString Expected = FString::JoinBy(R.Case->Expect.Actions, TEXT("/"), &ActionToString);
			const FString Cited = R.Outcome.CitedSources.IsEmpty() ? FString(TEXT("-")) : FString::Join(R.Outcome.CitedSources, TEXT(", "));
			Md.Appendf(TEXT("| %s | %s | %s | %s | %s | %s | %s |\n"), *R.Case->Id, *R.Case->Category,
				!R.bRan ? TEXT("미실행") : (R.Grade.bPass ? TEXT("통과") : TEXT("**실패**")),
				*Expected, R.bRan ? *ActionToString(R.Outcome.Action) : TEXT("-"), *Cell(DescribeChanges(R.Outcome)), *Cell(Cited));
		}

		Md.Append(TEXT("\n## 실패 사례\n\n"));
		bool bAnyFail = false;
		for (const FTunerEvalCaseResult& R : Run.Results)
		{
			if (R.Grade.bPass || !R.bRan)
			{
				continue;
			}
			bAnyFail = true;
			Md.Appendf(TEXT("### %s (%s)\n\n"), *R.Case->Id, *R.Case->Category);
			Md.Appendf(TEXT("- 요청: %s\n"), *Cell(R.Case->Request));
			Md.Appendf(TEXT("- 실제: %s, 변경 %s\n"), *ActionToString(R.Outcome.Action), *Cell(DescribeChanges(R.Outcome)));
			Md.Appendf(TEXT("- 실패 규칙: %s\n"), *Cell(R.Grade.DescribeFailures()));
			if (!R.Outcome.Note.IsEmpty())
			{
				Md.Appendf(TEXT("- 메모: %s\n"), *Cell(R.Outcome.Note));
			}
			Md.Append(TEXT("\n"));
		}
		if (!bAnyFail)
		{
			Md.Append(TEXT("(실행한 케이스 중 실패 없음)\n\n"));
		}

		const int32 NotRun = Run.NumNotRun();
		if (NotRun > 0)
		{
			Md.Append(TEXT("## 미실행\n\n"));
			for (const FTunerEvalCaseResult& R : Run.Results)
			{
				if (!R.bRan)
				{
					Md.Appendf(TEXT("- %s\n"), *R.Case->Id);
				}
			}
			Md.Append(TEXT("\n"));
		}

		if (Run.Warnings.Num() > 0)
		{
			Md.Append(TEXT("## 경고\n\n"));
			for (const FString& W : Run.Warnings)
			{
				Md.Appendf(TEXT("- %s\n"), *Cell(W));
			}
		}
		return FString(Md.ToView());
	}

	TValueOrError<FTunerEvalRunSummary, FString> GradeRun(const FString& RunId, const FString& CasesPath, const FString& CaseIdPrefix)
	{
		if (!Trace::IsValidId(RunId))
		{
			return MakeError(FString::Printf(TEXT("RunId '%s'는 쓸 수 없음(영숫자·-·_·., 1~64자)"), *RunId));
		}
		TValueOrError<TArray<FTunerEvalCase>, FString> Cases = LoadCases(CasesPath.IsEmpty() ? GetDefaultCasesPath() : CasesPath);
		if (Cases.HasError())
		{
			return MakeError(Cases.GetError());
		}
		const FString TracePath = Trace::GetTracePath(RunId);
		FString TraceText;
		if (!FFileHelper::LoadFileToString(TraceText, *TracePath))
		{
			return MakeError(FString::Printf(TEXT("추적 파일을 읽지 못함: %s"), *TracePath));
		}

		TArray<FTunerEvalCase> Selected = Cases.StealValue();
		if (!CaseIdPrefix.IsEmpty())
		{
			Selected.RemoveAll([&CaseIdPrefix](const FTunerEvalCase& C) { return !C.Id.StartsWith(CaseIdPrefix, ESearchCase::CaseSensitive); });
			if (Selected.IsEmpty())
			{
				return MakeError(FString::Printf(TEXT("접두사 '%s'로 시작하는 케이스 없음"), *CaseIdPrefix));
			}
		}

		// 근거 규칙(TargetInSource·NoSuperseded)용 출처 조회. 근거 케이스가 있을 때만 DesignDocs를 읽는다.
		FTunerEvalSourceLookup Lookup;
		if (Selected.ContainsByPredicate([](const FTunerEvalCase& C) { return C.Grounding.bEnabled; }))
		{
			TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
			if (Docs.HasError())
			{
				return MakeError(FString::Printf(TEXT("근거 케이스 채점에 필요한 DesignDocs를 읽지 못함: %s"), *Docs.GetError()));
			}
			Lookup = LyraTuner::Eval::MakeSourceLookup(Docs.GetValue());
		}

		const FTunerEvalRunResult Run = GradeTrace(Selected, RunId, TraceText, Lookup);
		FTunerEvalRunSummary Summary;
		Summary.RunId = RunId;
		Summary.Passed = Run.NumPassed();
		Summary.Total = Run.Results.Num();
		Summary.NotRun = Run.NumNotRun();
		Summary.TracePath = FPaths::ConvertRelativePathToFull(TracePath);
		Summary.ReportPath = FPaths::ConvertRelativePathToFull(Trace::GetReportPath(RunId));
		Summary.Markdown = MakeReportMarkdown(Run);

		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Summary.ReportPath), true);
		if (!FFileHelper::SaveStringToFile(Summary.Markdown, *Summary.ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return MakeError(FString::Printf(TEXT("리포트를 쓰지 못함: %s"), *Summary.ReportPath));
		}
		return MakeValue(MoveTemp(Summary));
	}
}

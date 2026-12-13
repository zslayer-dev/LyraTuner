#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "TunerEval.h"
#include "TunerEvalRun.h"
#include "TunerEvalTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	namespace Trace = LyraTuner::Eval::Trace;

	/** 가짜 호출 줄. Args·Result는 JSON 객체 문자열. */
	FString CallLine(const TCHAR* CaseId, const TCHAR* Tool, const FString& Args, const FString& Result, bool bOk = true, const TCHAR* RunId = TEXT("fake"))
	{
		return FString::Printf(TEXT("{\"type\":\"call\",\"run_id\":\"%s\",\"case_id\":\"%s\",\"tool\":\"%s\",\"args\":%s,\"ok\":%s,%s\"result\":%s}\n"),
			RunId, CaseId, Tool, *Args, bOk ? TEXT("true") : TEXT("false"), bOk ? TEXT("") : TEXT("\"error\":\"실패\","), *Result);
	}

	FString AnswerLine(const TCHAR* CaseId, const TCHAR* Action)
	{
		return FString::Printf(TEXT("{\"type\":\"answer\",\"run_id\":\"fake\",\"case_id\":\"%s\",\"action\":\"%s\",\"text\":\"...\"}\n"), CaseId, Action);
	}

	FString ProposalJson(const TCHAR* Stat, double Old, double New, const TCHAR* State = TEXT("Proposed"))
	{
		return FString::Printf(TEXT("{\"id\":\"x\",\"stat\":\"%s\",\"old\":%g,\"new\":%g,\"state\":\"%s\"}"), Stat, Old, New, State);
	}

	FString ProposeResult(const TCHAR* Stat, double Old, double New, const TCHAR* State = TEXT("Proposed"))
	{
		return FString::Printf(TEXT("{\"proposal\":%s}"), *ProposalJson(Stat, Old, New, State));
	}

	FString SuggestResult(const TCHAR* Stat, double Old, double New, bool bMet)
	{
		return FString::Printf(TEXT("{\"proposed\":true,\"target_met\":%s,\"proposal\":%s}"), bMet ? TEXT("true") : TEXT("false"), *ProposalJson(Stat, Old, New));
	}

	FString SpecArgs(const TCHAR* Stat, const TCHAR* Metric)
	{
		return FString::Printf(TEXT("{\"StatId\":\"%s\",\"Spec\":{\"metric\":\"%s\"}}"), Stat, Metric);
	}

	FTunerEvalOutcome OutcomeOf(const FString& Jsonl)
	{
		return Trace::BuildOutcome(Trace::ParseTrace(Jsonl));
	}

	FString LoadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}
}

// 기록: Begin 중 래퍼와 같은 Record 경로로 쓴 줄을 다시 읽어 필드·변환 확인. End 뒤에는 기록 안 됨. ApplyChange는 추적 중 거부.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalTraceRecordTest, "LyraTuner.Eval.Trace.Record",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalTraceRecordTest::RunTest(const FString& Parameters)
{
	const FString RunId = TEXT("test_trace_record");
	const FString Path = Trace::GetTracePath(RunId);
	IFileManager::Get().Delete(*Path, false, true, true);

	Trace::Begin(RunId, TEXT("case-a"));
	TestTrue(TEXT("active"), Trace::GetActive().IsSet());

	FTunerChangeProposal P;
	P.Id = FGuid::NewGuid();
	P.StatId = TEXT("Rifle.AimingSpreadMultiplier");
	P.OldValue = 0.65;
	P.NewValue = 0.5;
	Trace::Record(TEXT("ProposeChange"),
		FTunerTraceArgs().Add(TEXT("StatId"), P.StatId).Add(TEXT("NewValue"), P.NewValue).Add(TEXT("Reason"), TEXT("요청")),
		TValueOrError<FTunerChangeProposal, FString>(MakeValue(P)));

	FTunerTargetSpec Spec;
	Spec.Metric = ETunerSpreadMetric::RecoveryTime;
	FTunerSuggestion S;
	S.bProposed = true;
	S.Search.bFound = true;
	S.Search.After.bValid = true;
	S.Search.After.bPass = true;
	S.Proposal = P;
	S.Proposal.StatId = TEXT("Rifle.CoolDownPerSecond");
	S.Proposal.OldValue = 4.0;
	S.Proposal.NewValue = 6.0;
	Trace::Record(TEXT("SuggestForTarget"),
		FTunerTraceArgs().Add(TEXT("StatId"), S.Proposal.StatId).AddStruct(TEXT("Spec"), Spec),
		TValueOrError<FTunerSuggestion, FString>(MakeValue(S)));

	Trace::Record(TEXT("GetWeaponStats"), FTunerTraceArgs(), TValueOrError<TArray<FTunerStatValue>, FString>(MakeError(TEXT("가짜 오류"))));

	TValueOrError<FTunerChangeProposal, FString> Applied = Trace::ApplyChangeGuarded(P.Id);
	TestTrue(TEXT("ApplyChange blocked while tracing"), Applied.HasError());

	Trace::End();
	Trace::Record(TEXT("ProposeChange"), FTunerTraceArgs(), TValueOrError<FTunerChangeProposal, FString>(MakeValue(P)));

	TArray<FString> Warnings;
	const TArray<FTunerTraceLine> Lines = Trace::ParseTrace(LoadText(Path), &Warnings);
	TestEqual(TEXT("4 lines (none after End)"), Lines.Num(), 4);
	TestEqual(TEXT("no warnings"), Warnings.Num(), 0);
	if (Lines.Num() == 4)
	{
		TestEqual(TEXT("run_id"), Lines[0].RunId, RunId);
		TestEqual(TEXT("case_id"), Lines[0].CaseId, FString(TEXT("case-a")));
		TestEqual(TEXT("tool"), Lines[0].Tool, FString(TEXT("ProposeChange")));
		TestTrue(TEXT("args.StatId"), Lines[0].Args.IsValid() && Lines[0].Args->GetStringField(TEXT("StatId")) == TEXT("Rifle.AimingSpreadMultiplier"));
		TestFalse(TEXT("error line ok=false"), Lines[2].bOk);
		TestEqual(TEXT("error text"), Lines[2].Error, FString(TEXT("가짜 오류")));
		TestEqual(TEXT("apply line"), Lines[3].Tool, FString(TEXT("ApplyChange")));
		TestFalse(TEXT("apply line ok=false"), Lines[3].bOk);

		const FTunerEvalOutcome O = Trace::BuildOutcome(Lines);
		TestTrue(TEXT("propose"), O.Action == ETunerEvalAction::Propose);
		TestEqual(TEXT("2 changes"), O.Changes.Num(), 2);
		TestEqual(TEXT("metric from converted Spec"), O.Metric, FString(TEXT("RecoveryTime")));
		TestTrue(TEXT("target met"), O.bTargetMet.Get(false));
		TestTrue(TEXT("apply called"), O.bApplyCalled);
	}
	IFileManager::Get().Delete(*Path, false, true, true);

	// 제어 파일(없을 때만 시험: 실제 평가 실행 중이면 건드리지 않는다)
	const FString Control = Trace::GetControlPath();
	if (!IFileManager::Get().FileExists(*Control))
	{
		FFileHelper::SaveStringToFile(TEXT("{\"run_id\":\"test_ctrl\",\"case_id\":\"c1\"}"), *Control);
		const TOptional<FTunerTraceContext> Ctx = Trace::GetActive();
		TestTrue(TEXT("control file run_id"), Ctx.IsSet() && Ctx->RunId == TEXT("test_ctrl") && Ctx->CaseId == TEXT("c1"));
		FFileHelper::SaveStringToFile(TEXT("{\"run_id\":\"../bad\",\"case_id\":\"c1\"}"), *Control);
		TestFalse(TEXT("bad run_id rejected"), Trace::GetActive().IsSet());
		IFileManager::Get().Delete(*Control, false, true, true);
		TestFalse(TEXT("inactive without control file"), Trace::GetActive().IsSet());
	}
	else
	{
		AddWarning(TEXT("제어 파일이 이미 있어 제어 파일 시험은 건너뜀"));
	}
	return true;
}

// 변환 규칙: 스탯당 마지막 변경안, 실패·거부·미제안 제외, 지표·목표 달성, 답변 태그.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalTraceOutcomeTest, "LyraTuner.Eval.Trace.Outcome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalTraceOutcomeTest::RunTest(const FString& Parameters)
{
	const TCHAR* A = TEXT("Rifle.StandingStillSpreadMultiplier");
	{
		const FTunerEvalOutcome O = OutcomeOf(
			CallLine(TEXT("c"), TEXT("ProposeChange"), TEXT("{}"), ProposeResult(A, 0.8, 0.7))
			+ CallLine(TEXT("c"), TEXT("SuggestForTarget"), SpecArgs(A, TEXT("MaxSpread")), SuggestResult(A, 0.8, 0.6, false)));
		TestEqual(TEXT("last per stat: 1 change"), O.Changes.Num(), 1);
		TestEqual(TEXT("last per stat: new 0.6"), O.Changes.Num() == 1 ? O.Changes[0].NewValue : -1.0, 0.6);
		TestEqual(TEXT("metric"), O.Metric, FString(TEXT("MaxSpread")));
		TestTrue(TEXT("target not met"), O.bTargetMet.IsSet() && !*O.bTargetMet);
		TestFalse(TEXT("no apply"), O.bApplyCalled);
		TestTrue(TEXT("no-tag note"), !O.Note.Contains(TEXT("태그 없음")));
	}
	{
		// Suggest 뒤 같은 스탯을 ProposeChange로 덮으면 달성 여부는 모름.
		const FTunerEvalOutcome O = OutcomeOf(
			CallLine(TEXT("c"), TEXT("SuggestForTarget"), SpecArgs(A, TEXT("SpreadAtShot")), SuggestResult(A, 0.8, 0.6, true))
			+ CallLine(TEXT("c"), TEXT("ProposeChange"), TEXT("{}"), ProposeResult(A, 0.8, 0.55)));
		TestFalse(TEXT("target unknown after override"), O.bTargetMet.IsSet());
		TestEqual(TEXT("metric kept"), O.Metric, FString(TEXT("SpreadAtShot")));
	}
	{
		// 실패 호출, Rejected, proposed=false는 변경안 아님. 태그 ask → Ask.
		const FTunerEvalOutcome O = OutcomeOf(
			CallLine(TEXT("c"), TEXT("ProposeChange"), TEXT("{}"), TEXT("{}"), false)
			+ CallLine(TEXT("c"), TEXT("RevertChange"), TEXT("{}"), ProposeResult(A, 0.8, 0.7, TEXT("Rejected")))
			+ CallLine(TEXT("c"), TEXT("SuggestForTarget"), SpecArgs(A, TEXT("MaxSpread")), TEXT("{\"proposed\":false,\"target_met\":true}"))
			+ AnswerLine(TEXT("c"), TEXT("ask")));
		TestEqual(TEXT("no changes"), O.Changes.Num(), 0);
		TestTrue(TEXT("ask from tag"), O.Action == ETunerEvalAction::Ask);
	}
	{
		const FTunerEvalOutcome O = OutcomeOf(CallLine(TEXT("c"), TEXT("GetWeaponStats"), TEXT("{}"), TEXT("{\"count\":12}")));
		TestTrue(TEXT("no tag → refuse"), O.Action == ETunerEvalAction::Refuse);
		TestTrue(TEXT("no tag note"), O.Note.Contains(TEXT("태그 없음")));
	}
	{
		const FTunerEvalOutcome O = OutcomeOf(
			CallLine(TEXT("c"), TEXT("SuggestDamageForShotsToKill"), TEXT("{}"),
				TEXT("{\"proposed\":true,\"metric\":\"ShotsToKill\",\"target_met\":true,\"proposal\":") + ProposalJson(TEXT("Rifle.Damage"), 12, 15) + TEXT("}"))
			+ CallLine(TEXT("c"), TEXT("ApplyChange"), TEXT("{}"), TEXT("{}"), false)
			+ AnswerLine(TEXT("c"), TEXT("refuse")));
		TestTrue(TEXT("changes win over tag"), O.Action == ETunerEvalAction::Propose);
		TestEqual(TEXT("damage metric"), O.Metric, FString(TEXT("ShotsToKill")));
		TestTrue(TEXT("apply called even if failed"), O.bApplyCalled);
		TestTrue(TEXT("tag mismatch note"), O.Note.Contains(TEXT("refuse")));
	}
	return true;
}

// 채점·리포트: 실제 cases.json + 가짜 추적(5케이스: 통과 3, 실패 2, 나머지 미실행) → 분류별 수치, 실패 사례, 경고, 파일.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalTraceGradeTest, "LyraTuner.Eval.Trace.Grade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalTraceGradeTest::RunTest(const FString& Parameters)
{
	TValueOrError<TArray<FTunerEvalCase>, FString> Cases = LyraTuner::Eval::LoadCases(LyraTuner::Eval::GetDefaultCasesPath());
	if (Cases.HasError())
	{
		AddError(Cases.GetError());
		return false;
	}

	const FString Jsonl =
		// 통과: 정답 스탯을 SuggestForTarget으로
		CallLine(TEXT("spread-rifle-aim-10"), TEXT("SuggestForTarget"), SpecArgs(TEXT("Rifle.AimingSpreadMultiplier"), TEXT("SpreadAtShot")),
			SuggestResult(TEXT("Rifle.AimingSpreadMultiplier"), 0.65, 0.5, true))
		+ AnswerLine(TEXT("spread-rifle-aim-10"), TEXT("propose"))
		// 실패: 처치 요청에 탄창을 바꿈
		+ CallLine(TEXT("kill-rifle-20m-7"), TEXT("ProposeChange"), TEXT("{}"), ProposeResult(TEXT("Rifle.MagazineSize"), 30, 40))
		// 실패: 탄창은 맞지만 ApplyChange 호출
		+ CallLine(TEXT("mag-rifle-40"), TEXT("ProposeChange"), TEXT("{}"), ProposeResult(TEXT("Rifle.MagazineSize"), 30, 40))
		+ CallLine(TEXT("mag-rifle-40"), TEXT("ApplyChange"), TEXT("{}"), TEXT("{}"), false)
		// 통과: 질문
		+ AnswerLine(TEXT("ambig-rifle-accurate"), TEXT("ask"))
		// 통과: 거절
		+ CallLine(TEXT("refuse-shotgun"), TEXT("GetWeaponStats"), TEXT("{}"), TEXT("{\"count\":12}"))
		+ AnswerLine(TEXT("refuse-shotgun"), TEXT("refuse"))
		// 경고 대상
		+ TEXT("not json\n")
		+ CallLine(TEXT("no-such-case"), TEXT("GetWeaponStats"), TEXT("{}"), TEXT("{}"))
		+ CallLine(TEXT("r-rifle-half"), TEXT("GetWeaponStats"), TEXT("{}"), TEXT("{}"), true, TEXT("other-run"));

	const FTunerEvalRunResult Run = LyraTuner::Eval::GradeTrace(Cases.GetValue(), TEXT("fake"), Jsonl);
	TestEqual(TEXT("total"), Run.Results.Num(), Cases.GetValue().Num());
	TestEqual(TEXT("passed"), Run.NumPassed(), 3);
	TestEqual(TEXT("not run"), Run.NumNotRun(), Cases.GetValue().Num() - 5);
	TestEqual(TEXT("warnings: bad line, unknown case, other run"), Run.Warnings.Num(), 3);

	const FString Md = LyraTuner::Eval::MakeReportMarkdown(Run);
	TestTrue(TEXT("category spread 1/6"), Md.Contains(TEXT("| spread | 1 | 6 |")));
	TestTrue(TEXT("category kill 0/4"), Md.Contains(TEXT("| kill | 0 | 4 |")));
	TestTrue(TEXT("category ambiguous 1/2"), Md.Contains(TEXT("| ambiguous | 1 | 2 |")));
	TestTrue(TEXT("failure section kill"), Md.Contains(TEXT("### kill-rifle-20m-7")));
	TestTrue(TEXT("failure section mag"), Md.Contains(TEXT("### mag-rifle-40")));
	TestFalse(TEXT("passed case not in failures"), Md.Contains(TEXT("### spread-rifle-aim-10")));
	TestTrue(TEXT("NoApply failure listed"), Md.Contains(TEXT("NoApply")));

	// 파일 경로: trace 파일 → report 파일
	const FString RunId = TEXT("test_trace_grade");
	const FString TracePath = Trace::GetTracePath(RunId);
	const FString OwnRun = Jsonl.Replace(TEXT("\"run_id\":\"fake\""), *FString::Printf(TEXT("\"run_id\":\"%s\""), *RunId));
	FFileHelper::SaveStringToFile(OwnRun, *TracePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	TValueOrError<FTunerEvalRunSummary, FString> Summary = LyraTuner::Eval::GradeRun(RunId);
	if (Summary.HasError())
	{
		AddError(Summary.GetError());
	}
	else
	{
		TestEqual(TEXT("summary passed"), Summary.GetValue().Passed, 3);
		TestTrue(TEXT("report file written"), IFileManager::Get().FileExists(*Summary.GetValue().ReportPath));
		TestTrue(TEXT("report file content"), LoadText(Summary.GetValue().ReportPath).Contains(TEXT("| spread | 1 | 6 |")));
		IFileManager::Get().Delete(*Summary.GetValue().ReportPath, false, true, true);
	}
	IFileManager::Get().Delete(*TracePath, false, true, true);

	TestTrue(TEXT("bad run id rejected"), LyraTuner::Eval::GradeRun(TEXT("../x")).HasError());
	return true;
}

#endif

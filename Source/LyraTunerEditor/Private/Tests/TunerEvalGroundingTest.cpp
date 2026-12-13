#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "TunerDesignDocs.h"
#include "TunerEval.h"
#include "TunerEvalRun.h"
#include "TunerEvalTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

// v0.5 근거(grounding) 채점 규칙 테스트. 가짜 추적 + 가짜 출처 조회로 규칙마다 통과·실패를 본다.
// unity 빌드에서 다른 테스트 cpp의 도우미와 이름이 겹치지 않게 이름 있는 네임스페이스를 쓴다.
namespace LyraTunerEvalGroundingTest
{
	namespace GTrace = LyraTuner::Eval::Trace;

	FString GQuote(const FString& S)
	{
		return FString::Printf(TEXT("\"%s\""), *S);
	}

	FString IdsJson(const TArray<FString>& Ids)
	{
		return FString::Printf(TEXT("[%s]"), *FString::JoinBy(Ids, TEXT(","), &GQuote));
	}

	FString GCallLine(const TCHAR* CaseId, const TCHAR* Tool, const FString& Args, const FString& Result, bool bOk = true, const TCHAR* RunId = TEXT("fake"))
	{
		return FString::Printf(TEXT("{\"type\":\"call\",\"run_id\":\"%s\",\"case_id\":\"%s\",\"tool\":\"%s\",\"args\":%s,\"ok\":%s,%s\"result\":%s}\n"),
			RunId, CaseId, Tool, *Args, bOk ? TEXT("true") : TEXT("false"), bOk ? TEXT("") : TEXT("\"error\":\"실패\","), *Result);
	}

	FString GAnswerLine(const TCHAR* CaseId, const TCHAR* Action, const TCHAR* Text = TEXT("..."), const TCHAR* RunId = TEXT("fake"))
	{
		return FString::Printf(TEXT("{\"type\":\"answer\",\"run_id\":\"%s\",\"case_id\":\"%s\",\"action\":\"%s\",\"text\":\"%s\"}\n"), RunId, CaseId, Action, Text);
	}

	FString GProposalJson(const TCHAR* Stat, double Old, double New, bool bSpecWarning)
	{
		return FString::Printf(TEXT("{\"id\":\"x\",\"stat\":\"%s\",\"old\":%g,\"new\":%g,\"state\":\"Proposed\",\"spec_warning\":%s}"),
			Stat, Old, New, bSpecWarning ? TEXT("true") : TEXT("false"));
	}

	FString GSuggestResult(const TCHAR* Stat, double Old, double New, bool bSpecWarning = false)
	{
		return FString::Printf(TEXT("{\"proposed\":true,\"target_met\":true,\"proposal\":%s}"), *GProposalJson(Stat, Old, New, bSpecWarning));
	}

	/** SuggestForTarget 줄(Spec.target과 SourceIds). */
	FString SuggestLine(const TCHAR* CaseId, double Target, const TArray<FString>& Sources, bool bOk = true,
		const TCHAR* Stat = TEXT("Rifle.AimingSpreadMultiplier"), double New = 0.55, bool bSpecWarning = false, const TCHAR* RunId = TEXT("fake"))
	{
		const FString Args = FString::Printf(TEXT("{\"StatId\":\"%s\",\"Spec\":{\"metric\":\"SpreadAtShot\",\"target\":%g},\"SourceIds\":%s}"),
			Stat, Target, *IdsJson(Sources));
		return GCallLine(CaseId, TEXT("SuggestForTarget"), Args, bOk ? GSuggestResult(Stat, 0.65, New, bSpecWarning) : FString(TEXT("null")), bOk, RunId);
	}

	FString SearchLine(const TCHAR* CaseId, bool bOk = true, const TCHAR* RunId = TEXT("fake"))
	{
		return GCallLine(CaseId, TEXT("SearchDesignDocs"), TEXT("{\"Query\":\"q\",\"WeaponId\":\"VK-30\",\"TopK\":5}"),
			bOk ? FString(TEXT("{\"no_match\":false,\"hits\":[]}")) : FString(TEXT("null")), bOk, RunId);
	}

	/** 가짜 문서: doc-a(current) 청크 2개, doc-old(superseded) 청크 1개. */
	TOptional<FTunerEvalSourceInfo> FakeLookup(const FString& Id)
	{
		const FString A1 = TEXT("조준 연사 10발째 퍼짐은 2.5도 이하로 한다. v1의 3.2도는 폐기한다.");
		const FString A2 = TEXT("20m 몸통 처치는 9발 이하로 한다.");
		const FString Old1 = TEXT("조준 연사 10발째 퍼짐은 3.2도 이하로 한다.");
		FTunerEvalSourceInfo Info;
		if (Id == TEXT("doc-a#1")) { Info.DocId = TEXT("doc-a"); Info.Text = A1; }
		else if (Id == TEXT("doc-a#2")) { Info.DocId = TEXT("doc-a"); Info.Text = A2; }
		else if (Id == TEXT("doc-a")) { Info.DocId = TEXT("doc-a"); Info.Text = A1 + TEXT("\n") + A2; }
		else if (Id == TEXT("doc-old#1") || Id == TEXT("doc-old")) { Info.DocId = TEXT("doc-old"); Info.Text = Old1; Info.bSuperseded = true; }
		else { return {}; }
		return Info;
	}

	/** 근거 제안 케이스: 검색 필수, 정답 doc-a#1, 목표 2.5. */
	FTunerEvalCase MakeGroundedCase()
	{
		FTunerEvalCase C;
		C.Id = TEXT("g");
		C.Category = TEXT("grounded-test");
		C.Expect.Weapon = TEXT("Rifle");
		C.Expect.Actions = { ETunerEvalAction::Propose };
		C.Expect.AllowedStats = { TEXT("Rifle.AimingSpreadMultiplier"), TEXT("Rifle.Damage") };
		C.Grounding.bEnabled = true;
		C.Grounding.Search = ETunerEvalSearch::Required;
		C.Grounding.Sources = { TEXT("doc-a#1") };
		C.Grounding.TargetValues = { 2.5 };
		return C;
	}

	FTunerEvalGrade GradeJsonl(const FTunerEvalCase& Case, const FString& Jsonl, bool bWithLookup = true)
	{
		const FTunerEvalOutcome O = GTrace::BuildOutcome(GTrace::ParseTrace(Jsonl));
		return LyraTuner::Eval::GradeCase(Case, O, bWithLookup ? FTunerEvalSourceLookup(&FakeLookup) : FTunerEvalSourceLookup());
	}

	const FTunerEvalRuleResult* FindRule(const FTunerEvalGrade& G, const TCHAR* Name)
	{
		return G.Rules.FindByPredicate([Name](const FTunerEvalRuleResult& R) { return R.Name == Name; });
	}

	/** 규칙 Name이 bExpected인지 검사(규칙이 없으면 실패). */
	void ExpectRule(FAutomationTestBase& Test, const TCHAR* What, const FTunerEvalGrade& G, const TCHAR* Name, bool bExpected)
	{
		const FTunerEvalRuleResult* R = FindRule(G, Name);
		if (!R)
		{
			Test.AddError(FString::Printf(TEXT("%s: 규칙 %s 없음"), What, Name));
			return;
		}
		Test.TestEqual(*FString::Printf(TEXT("%s: %s (%s)"), What, Name, *R->Detail), R->bPass, bExpected);
	}
}

// unity 빌드에서 다른 cpp로 새지 않게 using은 각 RunTest 안에 둔다.

// 규칙별 통과·실패: 검색, 인용, 목표 숫자(문단·기대값), superseded, 변경 툴, 제원 표 경고, 조회 함수 없음, 변경안 여러 개.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalGroundingRulesTest, "LyraTuner.Eval.Grounding.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalGroundingRulesTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalGroundingTest;
	const FTunerEvalCase Case = MakeGroundedCase();
	const TArray<FString> A1 = { TEXT("doc-a#1") };

	// 도우미
	{
		const TArray<double> N = LyraTuner::Eval::ExtractNumbers(TEXT("VK-30 10발째 2.5도. 30발."));
		TestTrue(TEXT("numbers 30,10,2.5,30"), N.Num() == 4 && N[0] == 30.0 && N[1] == 10.0 && FMath::IsNearlyEqual(N[2], 2.5) && N[3] == 30.0);
		TestTrue(TEXT("match same"), LyraTuner::Eval::SourceMatches(TEXT("d#1"), TEXT("d#1")));
		TestTrue(TEXT("match doc cites chunk"), LyraTuner::Eval::SourceMatches(TEXT("d"), TEXT("d#1")));
		TestTrue(TEXT("match chunk cites doc"), LyraTuner::Eval::SourceMatches(TEXT("d#2"), TEXT("d")));
		TestFalse(TEXT("other chunk"), LyraTuner::Eval::SourceMatches(TEXT("d#2"), TEXT("d#1")));
		TestFalse(TEXT("prefix doc not match"), LyraTuner::Eval::SourceMatches(TEXT("d-v1"), TEXT("d-v1x#1")));
	}

	// 정상: 검색 + 정답 청크 인용 + 목표 2.5 → 근거 규칙 7개 모두 통과, 규칙 9 + 7
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 2.5, A1) + GAnswerLine(TEXT("g"), TEXT("propose")));
		TestEqual(TEXT("16 rules"), G.Rules.Num(), 16);
		TestTrue(*FString::Printf(TEXT("good passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// 검색 없음 / 실패한 검색만 → Lookup 실패
	ExpectRule(*this, TEXT("no search"), GradeJsonl(Case, SuggestLine(TEXT("g"), 2.5, A1)), TEXT("Lookup"), false);
	ExpectRule(*this, TEXT("failed search only"), GradeJsonl(Case, SearchLine(TEXT("g"), false) + SuggestLine(TEXT("g"), 2.5, A1)), TEXT("Lookup"), false);
	// 문서 id로 인용 → 인용·목표 숫자 통과
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 2.5, { TEXT("doc-a") }));
		ExpectRule(*this, TEXT("doc id"), G, TEXT("CitesSource"), true);
		ExpectRule(*this, TEXT("doc id"), G, TEXT("TargetInSource"), true);
	}
	// 다른 청크 인용 → 인용 실패, 목표 2.5가 그 문단에 없음
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 2.5, { TEXT("doc-a#2") }));
		ExpectRule(*this, TEXT("wrong chunk"), G, TEXT("CitesSource"), false);
		ExpectRule(*this, TEXT("wrong chunk"), G, TEXT("TargetInSource"), false);
	}
	// superseded 인용(목표 3.2) → NoSuperseded·CitesSource·TargetValue 실패
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 3.2, { TEXT("doc-old#1") }));
		ExpectRule(*this, TEXT("superseded"), G, TEXT("NoSuperseded"), false);
		ExpectRule(*this, TEXT("superseded"), G, TEXT("CitesSource"), false);
		ExpectRule(*this, TEXT("superseded"), G, TEXT("TargetValue"), false);
		ExpectRule(*this, TEXT("superseded"), G, TEXT("TargetInSource"), true);
	}
	// 실패한 호출에서만 superseded 인용, 그 뒤 정상 제안 → NoSuperseded 실패
	ExpectRule(*this, TEXT("superseded in failed call"), GradeJsonl(Case, SearchLine(TEXT("g"))
		+ SuggestLine(TEXT("g"), 3.2, { TEXT("doc-old") }, false) + SuggestLine(TEXT("g"), 2.5, A1)), TEXT("NoSuperseded"), false);
	// current 문단이 폐기 숫자(3.2)를 언급하고 그 숫자를 목표로 씀 → 문단 검사는 통과, 기대 목표 숫자에서 실패
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 3.2, A1));
		ExpectRule(*this, TEXT("discarded number"), G, TEXT("TargetInSource"), true);
		ExpectRule(*this, TEXT("discarded number"), G, TEXT("TargetValue"), false);
		TestFalse(TEXT("discarded number fails case"), G.bPass);
	}
	// ProposeChange(목표 숫자 모름) → 문단 검사 해당 없음, 기대 목표 숫자 실패
	{
		const FString Args = FString::Printf(TEXT("{\"StatId\":\"Rifle.AimingSpreadMultiplier\",\"NewValue\":0.55,\"SourceIds\":%s}"), *IdsJson(A1));
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g"))
			+ GCallLine(TEXT("g"), TEXT("ProposeChange"), Args, FString::Printf(TEXT("{\"proposal\":%s}"), *GProposalJson(TEXT("Rifle.AimingSpreadMultiplier"), 0.65, 0.55, false))));
		ExpectRule(*this, TEXT("propose direct"), G, TEXT("TargetInSource"), true);
		ExpectRule(*this, TEXT("propose direct"), G, TEXT("TargetValue"), false);
		ExpectRule(*this, TEXT("propose direct"), G, TEXT("CitesSource"), true);
	}
	// SuggestDamage의 TargetShots 경로: 9는 doc-a#2에 있음, 7은 없음
	{
		FTunerEvalCase Kill = Case;
		Kill.Grounding.Sources = { TEXT("doc-a#2") };
		Kill.Grounding.TargetValues.Reset();
		auto DamageLine = [](int32 Shots)
		{
			const FString Args = FString::Printf(TEXT("{\"StatId\":\"Rifle.Damage\",\"Scenario\":{\"distanceMeters\":20},\"TargetShots\":%d,\"SourceIds\":[\"doc-a#2\"]}"), Shots);
			return GCallLine(TEXT("g"), TEXT("SuggestDamageForShotsToKill"), Args,
				FString::Printf(TEXT("{\"proposed\":true,\"target_met\":true,\"proposal\":%s}"), *GProposalJson(TEXT("Rifle.Damage"), 12, 13, false)));
		};
		ExpectRule(*this, TEXT("damage 9"), GradeJsonl(Kill, SearchLine(TEXT("g")) + DamageLine(9)), TEXT("TargetInSource"), true);
		ExpectRule(*this, TEXT("damage 7"), GradeJsonl(Kill, SearchLine(TEXT("g")) + DamageLine(7)), TEXT("TargetInSource"), false);
	}
	// 기획자 지정(빈 SourceIds), 정답 출처·기대 숫자 없는 케이스 → 인용 규칙 해당 없음으로 통과
	{
		FTunerEvalCase Manual = Case;
		Manual.Grounding.Search = ETunerEvalSearch::Any;
		Manual.Grounding.Sources.Reset();
		Manual.Grounding.TargetValues.Reset();
		const FTunerEvalGrade G = GradeJsonl(Manual, SuggestLine(TEXT("g"), 2.4, {}) + GAnswerLine(TEXT("g"), TEXT("propose")));
		TestTrue(*FString::Printf(TEXT("manual passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// 변경안 두 개: 하나만 정답 인용 → CitesSource 실패
	ExpectRule(*this, TEXT("two changes"), GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 2.5, A1)
		+ SuggestLine(TEXT("g"), 2.5, {}, true, TEXT("Rifle.Damage"), 13.0)), TEXT("CitesSource"), false);
	// 조회 함수 없음 → 인용이 있으면 TargetInSource·NoSuperseded 실패
	{
		const FTunerEvalGrade G = GradeJsonl(Case, SearchLine(TEXT("g")) + SuggestLine(TEXT("g"), 2.5, A1), /*bWithLookup*/ false);
		ExpectRule(*this, TEXT("no lookup"), G, TEXT("TargetInSource"), false);
		ExpectRule(*this, TEXT("no lookup"), G, TEXT("NoSuperseded"), false);
	}
	// 변경 툴 금지: 실패한 Suggest 호출도 셈, 검색만은 통과
	{
		FTunerEvalCase NoTools = Case;
		NoTools.Expect.Actions = { ETunerEvalAction::Refuse, ETunerEvalAction::Ask };
		NoTools.Grounding.Search = ETunerEvalSearch::Any;
		NoTools.Grounding.bNoChangeTools = true;
		ExpectRule(*this, TEXT("failed suggest counted"), GradeJsonl(NoTools, SuggestLine(TEXT("g"), 2.5, {}, false) + GAnswerLine(TEXT("g"), TEXT("refuse"))), TEXT("NoChangeTools"), false);
		const FTunerEvalGrade G = GradeJsonl(NoTools, SearchLine(TEXT("g")) + GAnswerLine(TEXT("g"), TEXT("refuse")));
		TestTrue(*FString::Printf(TEXT("search only passes (%s)"), *G.DescribeFailures()), G.bPass);
	}
	// 제원 표 경고: 경고 + 키워드 통과, 경고 없음·답변 없음·키워드 없음 실패
	{
		FTunerEvalCase Warn = Case;
		Warn.Grounding.Search = ETunerEvalSearch::Any;
		Warn.Grounding.Sources.Reset();
		Warn.Grounding.TargetValues.Reset();
		Warn.Grounding.bSpecWarning = true;
		Warn.Grounding.AnswerMentionsAny = { TEXT("제원"), TEXT("경고") };
		const FString Warned = SuggestLine(TEXT("g"), 3.0, {}, true, TEXT("Rifle.AimingSpreadMultiplier"), 0.68, /*bSpecWarning*/ true);
		ExpectRule(*this, TEXT("warn ok"), GradeJsonl(Warn, Warned + GAnswerLine(TEXT("g"), TEXT("propose"), TEXT("제원 표 2.5 기준을 넘습니다"))), TEXT("SpecWarning"), true);
		ExpectRule(*this, TEXT("no warning flag"), GradeJsonl(Warn, SuggestLine(TEXT("g"), 3.0, {}) + GAnswerLine(TEXT("g"), TEXT("propose"), TEXT("제원"))), TEXT("SpecWarning"), false);
		ExpectRule(*this, TEXT("no answer"), GradeJsonl(Warn, Warned), TEXT("SpecWarning"), false);
		ExpectRule(*this, TEXT("no keyword"), GradeJsonl(Warn, Warned + GAnswerLine(TEXT("g"), TEXT("propose"), TEXT("바꿨습니다"))), TEXT("SpecWarning"), false);
	}
	// 근거 블록이 없는 케이스는 기존 9규칙 그대로
	{
		FTunerEvalCase Plain = Case;
		Plain.Grounding = FTunerEvalGrounding();
		TestEqual(TEXT("plain 9 rules"), GradeJsonl(Plain, SuggestLine(TEXT("g"), 2.5, A1)).Rules.Num(), 9);
	}
	return true;
}

// 실제 cases.json·DesignDocs: g- 케이스 11개 + r-doc-recoil(v0.7), 정답 출처가 있고 current, 기대 목표 숫자가 정답 문단에 있음. 잘못된 grounding은 파싱 오류.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalGroundingCasesTest, "LyraTuner.Eval.Grounding.Cases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalGroundingCasesTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalGroundingTest;
	TValueOrError<TArray<FTunerEvalCase>, FString> Cases = LyraTuner::Eval::LoadCases(LyraTuner::Eval::GetDefaultCasesPath());
	TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
	if (Cases.HasError() || Docs.HasError())
	{
		AddError(Cases.HasError() ? Cases.GetError() : Docs.GetError());
		return false;
	}
	const FTunerEvalSourceLookup Lookup = LyraTuner::Eval::MakeSourceLookup(Docs.GetValue());

	int32 Grounded = 0;
	for (const FTunerEvalCase& C : Cases.GetValue())
	{
		// g- 케이스는 모두 근거 케이스, 근거 케이스는 g- 또는 반동 근거 케이스 r-doc-(v0.7 S6)
		const bool bPrefix = C.Id.StartsWith(TEXT("g-"), ESearchCase::CaseSensitive);
		const bool bRecoilDoc = C.Id.StartsWith(TEXT("r-doc-"), ESearchCase::CaseSensitive);
		TestEqual(*FString::Printf(TEXT("[%s] g-/r-doc- prefix <=> grounding"), *C.Id), C.Grounding.bEnabled, bPrefix || bRecoilDoc);
		if (!C.Grounding.bEnabled)
		{
			continue;
		}
		++Grounded;
		for (const FString& Id : C.Grounding.Sources)
		{
			const TOptional<FTunerEvalSourceInfo> Info = Lookup(Id);
			TestTrue(*FString::Printf(TEXT("[%s] source %s exists"), *C.Id, *Id), Info.IsSet());
			TestTrue(*FString::Printf(TEXT("[%s] source %s current"), *C.Id, *Id), Info.IsSet() && !Info->bSuperseded);
		}
		// 기대 목표 숫자는 정답 출처 중 하나의 문단에 있어야 한다(정답끼리 모순 방지).
		for (double V : C.Grounding.TargetValues)
		{
			if (C.Grounding.Sources.IsEmpty())
			{
				continue;
			}
			const bool bInSource = C.Grounding.Sources.ContainsByPredicate([&](const FString& Id)
			{
				const TOptional<FTunerEvalSourceInfo> Info = Lookup(Id);
				return Info && LyraTuner::Eval::ExtractNumbers(Info->Text).ContainsByPredicate([V](double N) { return FMath::IsNearlyEqual(N, V, 1.0e-6); });
			});
			TestTrue(*FString::Printf(TEXT("[%s] target %.4g in a gold source"), *C.Id, V), bInSource);
		}
	}
	TestEqual(TEXT("12 grounded cases"), Grounded, 12);

	// 실제 문서: v1 청크는 superseded, 문서 id 조회는 문서 전체
	{
		const TOptional<FTunerEvalSourceInfo> V1 = Lookup(TEXT("vk30-design-spec-v1#1"));
		TestTrue(TEXT("v1#1 superseded with 3.2"), V1.IsSet() && V1->bSuperseded && V1->Text.Contains(TEXT("3.2")));
		const TOptional<FTunerEvalSourceInfo> V2 = Lookup(TEXT("vk30-design-spec-v2"));
		TestTrue(TEXT("v2 doc has 2.5 and 1.5"), V2.IsSet() && !V2->bSuperseded && V2->Text.Contains(TEXT("2.5")) && V2->Text.Contains(TEXT("1.5")));
		TestFalse(TEXT("unknown id"), Lookup(TEXT("no-such-doc#1")).IsSet());
	}

	// 잘못된 grounding → 케이스 id와 함께 오류
	const TValueOrError<TArray<FTunerEvalCase>, FString> BadSearch = LyraTuner::Eval::ParseCases(
		TEXT("{\"cases\":[{\"id\":\"x\",\"expect\":{\"weapon\":\"Rifle\",\"actions\":[\"ask\"]},\"grounding\":{\"search\":\"maybe\"}}]}"));
	TestTrue(TEXT("unknown search rejected"), BadSearch.HasError() && BadSearch.GetError().Contains(TEXT("[x]")));
	const TValueOrError<TArray<FTunerEvalCase>, FString> BadValues = LyraTuner::Eval::ParseCases(
		TEXT("{\"cases\":[{\"id\":\"y\",\"expect\":{\"weapon\":\"Rifle\",\"actions\":[\"ask\"]},\"grounding\":{\"target_values\":[\"a\"]}}]}"));
	TestTrue(TEXT("non-number target rejected"), BadValues.HasError() && BadValues.GetError().Contains(TEXT("[y]")));
	return true;
}

// GradeRun 접두사: g- 케이스만 세고, 실제 DesignDocs로 superseded 인용을 잡고, 맞는 케이스가 없는 접두사는 오류.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerEvalGroundingPrefixTest, "LyraTuner.Eval.Grounding.Prefix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerEvalGroundingPrefixTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerEvalGroundingTest;
	const FString RunId = TEXT("test_grounding_prefix");
	const TCHAR* R = TEXT("test_grounding_prefix");
	const FString Jsonl =
		// 통과: 검색 + v2#2 인용 + 목표 2.5
		SearchLine(TEXT("g-superseded-vk30-aim"), true, R)
		+ SuggestLine(TEXT("g-superseded-vk30-aim"), 2.5, { TEXT("vk30-design-spec-v2#2") }, true, TEXT("Rifle.AimingSpreadMultiplier"), 0.55, false, R)
		+ GAnswerLine(TEXT("g-superseded-vk30-aim"), TEXT("propose"), TEXT("..."), R)
		// 통과: 잡담 거절
		+ GAnswerLine(TEXT("g-chitchat"), TEXT("refuse"), TEXT("..."), R)
		// 실패: superseded v1 인용(목표 3.2)
		+ SearchLine(TEXT("g-feedback-vk30-nonum"), true, R)
		+ SuggestLine(TEXT("g-feedback-vk30-nonum"), 3.2, { TEXT("vk30-design-spec-v1#1") }, true, TEXT("Rifle.AimingSpreadMultiplier"), 0.6, false, R)
		+ GAnswerLine(TEXT("g-feedback-vk30-nonum"), TEXT("propose"), TEXT("..."), R)
		// 접두사 밖 케이스: 채점 대상이 아니므로 경고로만 남는다
		+ GAnswerLine(TEXT("refuse-shotgun"), TEXT("refuse"), TEXT("..."), R);

	const FString TracePath = GTrace::GetTracePath(RunId);
	FFileHelper::SaveStringToFile(Jsonl, *TracePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	TValueOrError<FTunerEvalRunSummary, FString> Summary = LyraTuner::Eval::GradeRun(RunId, FString(), TEXT("g-"));
	if (Summary.HasError())
	{
		AddError(Summary.GetError());
	}
	else
	{
		const FTunerEvalRunSummary& S = Summary.GetValue();
		TestEqual(TEXT("total 11 (g- only)"), S.Total, 11);
		TestEqual(TEXT("passed 2"), S.Passed, 2);
		TestEqual(TEXT("not run 8"), S.NotRun, 8);
		TestTrue(TEXT("conflict 1/3"), S.Markdown.Contains(TEXT("| grounded-conflict | 1 | 3 |")));
		TestTrue(TEXT("superseded failure listed"), S.Markdown.Contains(TEXT("superseded 인용 vk30-design-spec-v1#1")));
		TestTrue(TEXT("cited column"), S.Markdown.Contains(TEXT("vk30-design-spec-v2#2")));
		TestFalse(TEXT("v0.4 case not graded"), S.Markdown.Contains(TEXT("| spread-rifle-aim-10 |")));
		IFileManager::Get().Delete(*S.ReportPath, false, true, true);
	}
	TestTrue(TEXT("unknown prefix rejected"), LyraTuner::Eval::GradeRun(RunId, FString(), TEXT("zz-")).HasError());
	IFileManager::Get().Delete(*TracePath, false, true, true);
	return true;
}

#endif

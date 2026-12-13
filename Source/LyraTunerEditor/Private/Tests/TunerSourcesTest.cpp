#include "Misc/AutomationTest.h"
#include "TunerApproval.h"
#include "TunerChangeOps.h"
#include "TunerDamageModel.h"
#include "TunerGrounding.h"
#include "TunerStatOps.h"
#include "TunerSuggest.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * v0.5 S3: 변경안 근거(SourceIds)와 제원 표 경고.
 * 변경안은 Proposed로 만든 뒤 Rejected로 정리한다(값을 바꾸지 않음). Revert 테스트만 메모리에 적용하고 FScopedStatRestore로 복원한다.
 */
namespace LyraTunerSourcesTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const FName RifleAim(TEXT("Rifle.AimingSpreadMultiplier"));
	const FName RifleDamage(TEXT("Rifle.Damage"));
	/** VK-30 설정서 v2 "정확도 목표" 청크. */
	const TCHAR* AimChunk = TEXT("vk30-design-spec-v2#2");
	const TCHAR* SpecDoc = TEXT("vk30-design-spec-v2");

	/** 테스트가 만든 Proposed 변경안을 거부 상태로 정리한다. */
	void Discard(const FTunerChangeProposal& Proposal)
	{
		if (Proposal.State == ETunerProposalState::Proposed)
		{
			(void)LyraTuner::RejectChange(Proposal.Id);
		}
	}

	const FTunerSpecCheck* FindCheck(const FTunerChangeProposal& Proposal, const TCHAR* TargetId)
	{
		return Proposal.SpecChecks.FindByPredicate([TargetId](const FTunerSpecCheck& Check) { return Check.TargetId == TargetId; });
	}

	/** VK-30 제원 표 "10발째 조준 퍼짐 <= 2.5"와 같은 목표. */
	FTunerTargetSpec MakeAimSpec(double Target)
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
		Spec.ShotIndex = 10;
		Spec.Scenario.ShotCount = 10;
		Spec.Scenario.bAiming = true;
		Spec.Scenario.bStandingStill = true;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = Target;
		return Spec;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSourcesProposeTest, "LyraTuner.Docs.Sources.Propose", LyraTunerSourcesTest::Flags)

bool FTunerSourcesProposeTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	// 없는 id, 섞인 목록, 빈 문자열은 거부(변경안을 만들지 않음).
	TestTrue(TEXT("Unknown source rejected"), LyraTuner::ProposeChange(RifleAim, 0.7, TEXT(""), { TEXT("no-such-doc#1") }).HasError());
	TestTrue(TEXT("Mixed known/unknown rejected"), LyraTuner::ProposeChange(RifleAim, 0.7, TEXT(""), { AimChunk, TEXT("no-such-doc") }).HasError());
	TestTrue(TEXT("Empty string id rejected"), LyraTuner::ProposeChange(RifleAim, 0.7, TEXT(""), { TEXT("") }).HasError());

	// 빈 배열 = 기획자 지정.
	TValueOrError<FTunerChangeProposal, FString> Designer = LyraTuner::ProposeChange(RifleAim, 0.7, TEXT("기획자 숫자"));
	if (TestFalse(TEXT("Empty SourceIds accepted"), Designer.HasError()))
	{
		TestEqual(TEXT("No sources"), Designer.GetValue().Sources.Num(), 0);
		TestTrue(TEXT("Grounding says designer-specified"), Designer.GetValue().Grounding.Contains(TEXT("기획자 지정")));
		Discard(Designer.GetValue());
	}
	else
	{
		AddError(Designer.GetError());
	}

	// 청크 id + 문서 id 허용, 중복은 하나로.
	TValueOrError<FTunerChangeProposal, FString> Grounded = LyraTuner::ProposeChange(RifleAim, 0.7, TEXT("설정서대로"), { AimChunk, SpecDoc, AimChunk });
	if (TestFalse(TEXT("Chunk + doc ids accepted"), Grounded.HasError()))
	{
		const TArray<FTunerSourceRef>& Sources = Grounded.GetValue().Sources;
		if (TestEqual(TEXT("Duplicate merged"), Sources.Num(), 2))
		{
			TestEqual(TEXT("Chunk id kept"), Sources[0].Id, FString(AimChunk));
			TestEqual(TEXT("Chunk doc id"), Sources[0].DocId, FString(SpecDoc));
			TestFalse(TEXT("Chunk heading"), Sources[0].Heading.IsEmpty());
			TestFalse(TEXT("Chunk quote"), Sources[0].Quote.IsEmpty());
			TestEqual(TEXT("Chunk status"), Sources[0].Status, FString(TEXT("current")));
			TestEqual(TEXT("Doc id kept"), Sources[1].Id, FString(SpecDoc));
			TestTrue(TEXT("Doc id has no heading"), Sources[1].Heading.IsEmpty());
			TestEqual(TEXT("Doc quote = title"), Sources[1].Quote, Sources[1].DocTitle);
		}
		TestTrue(TEXT("Grounding lists chunk"), Grounded.GetValue().Grounding.Contains(AimChunk));
		Discard(Grounded.GetValue());
	}
	else
	{
		AddError(Grounded.GetError());
	}

	// 문서 집합에서 사라진 id(되돌리기 때 문서가 없어진 경우와 같은 경로): 빈 문서 집합이면 거부.
	const FTunerDesignDocs EmptyDocs{};
	TestTrue(TEXT("Missing doc rejected by ResolveSources"), LyraTuner::Grounding::ResolveSources(EmptyDocs, { SpecDoc }).HasError());
	TValueOrError<TArray<FTunerSourceRef>, FString> NoIds = LyraTuner::Grounding::ResolveSources(EmptyDocs, {});
	TestTrue(TEXT("Empty ids need no docs"), NoIds.HasValue() && NoIds.GetValue().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSourcesSuggestTest, "LyraTuner.Docs.Sources.Suggest", LyraTunerSourcesTest::Flags)

bool FTunerSourcesSuggestTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	TestTrue(TEXT("Unknown source rejected"),
		LyraTuner::Suggest::SuggestForTarget(RifleAim, MakeAimSpec(2.5), TEXT(""), { TEXT("no-such-doc") }).HasError());
	// 이미 충족(변경안 없음)인 목표에서도 없는 id는 거부한다.
	TestTrue(TEXT("Unknown source rejected even when already satisfied"),
		LyraTuner::Suggest::SuggestForTarget(RifleAim, MakeAimSpec(50.0), TEXT(""), { TEXT("no-such-doc") }).HasError());

	TValueOrError<FTunerSuggestion, FString> R = LyraTuner::Suggest::SuggestForTarget(RifleAim, MakeAimSpec(2.5), TEXT("설정서대로"), { AimChunk });
	if (!TestFalse(TEXT("Grounded suggest"), R.HasError()))
	{
		AddError(R.GetError());
		return false;
	}
	if (TestTrue(TEXT("Proposed"), R.GetValue().bProposed))
	{
		const FTunerChangeProposal& P = R.GetValue().Proposal;
		TestTrue(TEXT("Proposal carries source"), P.Sources.Num() == 1 && P.Sources[0].Id == AimChunk);
		TestTrue(TEXT("Markdown shows grounding"), R.GetValue().Markdown.Contains(TEXT("근거:")) && R.GetValue().Markdown.Contains(AimChunk));
		TestTrue(TEXT("Markdown shows spec check"), R.GetValue().Markdown.Contains(TEXT("제원 표")));
		// 목표를 맞추는 제안이므로 조준 퍼짐 목표는 통과, 경고 없음(plan-check R1).
		const FTunerSpecCheck* Aim = FindCheck(P, TEXT("vk30-spread-aim-10"));
		TestTrue(TEXT("Aim target passes after"), Aim && Aim->bChecked && Aim->bPassAfter && !Aim->bWarning);
		TestFalse(TEXT("No spec warning when meeting target"), P.bSpecWarning);
		Discard(P);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSourcesDamageTest, "LyraTuner.Docs.Sources.Damage", LyraTunerSourcesTest::Flags)

bool FTunerSourcesDamageTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	FTunerKillScenario Scenario;
	Scenario.DistanceMeters = 20.0;
	TestTrue(TEXT("Unknown source rejected"),
		LyraTuner::Damage::SuggestDamageForShotsToKill(RifleDamage, Scenario, 8, TEXT(""), { TEXT("no-such-doc") }).HasError());

	TValueOrError<FTunerDamageSuggestion, FString> R =
		LyraTuner::Damage::SuggestDamageForShotsToKill(RifleDamage, Scenario, 8, TEXT("분석 문서대로"), { TEXT("vk30-ttk-analysis") });
	if (!TestFalse(TEXT("Grounded damage suggest"), R.HasError()))
	{
		AddError(R.GetError());
		return false;
	}
	if (TestTrue(TEXT("Proposed"), R.GetValue().bProposed))
	{
		const FTunerChangeProposal& P = R.GetValue().Proposal;
		TestTrue(TEXT("Proposal carries doc source"), P.Sources.Num() == 1 && P.Sources[0].DocId == TEXT("vk30-ttk-analysis"));
		TestTrue(TEXT("Markdown shows grounding"), R.GetValue().Markdown.Contains(TEXT("vk30-ttk-analysis")));
		const FTunerSpecCheck* Ttk = FindCheck(P, TEXT("vk30-ttk-20m-body"));
		TestTrue(TEXT("TTK target checked and passes (8 <= 9)"), Ttk && Ttk->bChecked && Ttk->bPassAfter && FMath::IsNearlyEqual(Ttk->After, 8.0));
		Discard(P);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSourcesRevertTest, "LyraTuner.Docs.Sources.Revert", LyraTunerSourcesTest::Flags)

bool FTunerSourcesRevertTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	FScopedStatRestore Restore(RifleAim);
	if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()))
	{
		return false;
	}

	TValueOrError<FTunerChangeProposal, FString> P = LyraTuner::ProposeChange(RifleAim, 0.7, TEXT("test sources"), { AimChunk });
	if (!TestFalse(TEXT("Propose"), P.HasError()))
	{
		AddError(P.GetError());
		return false;
	}
	if (!TestFalse(TEXT("Apply in memory"), LyraTuner::ApplyChange(P.GetValue().Id).HasError()))
	{
		return false;
	}

	TValueOrError<FTunerChangeProposal, FString> Revert = LyraTuner::MakeRevertProposal(P.GetValue().Id);
	if (!TestFalse(TEXT("Make revert"), Revert.HasError()))
	{
		AddError(Revert.GetError());
		return false;
	}
	const FTunerChangeProposal& R = Revert.GetValue();
	TestTrue(TEXT("Revert inherits sources"), R.Sources.Num() == 1 && R.Sources[0].Id == AimChunk);
	TestTrue(TEXT("Revert grounding lists source"), R.Grounding.Contains(AimChunk));
	TestTrue(TEXT("Revert links original"), R.RevertOf == P.GetValue().Id);
	Discard(R);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSourcesApprovalTest, "LyraTuner.Docs.Sources.Approval", LyraTunerSourcesTest::Flags)

/** 승인 대화상자에 넘어가는 변경안에 근거·제원 표 문구가 있는지. 가짜 승인자가 '아니오'를 돌려주므로 값은 바뀌지 않는다. */
bool FTunerSourcesApprovalTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	TValueOrError<FTunerChangeProposal, FString> P = LyraTuner::ProposeChange(RifleAim, 0.6, TEXT("설정서대로"), { AimChunk });
	if (!TestFalse(TEXT("Propose"), P.HasError()))
	{
		AddError(P.GetError());
		return false;
	}

	FString Seen;
	const TValueOrError<FTunerChangeProposal, FString> Result = LyraTuner::ApproveAndApply(P.GetValue().Id,
		[&Seen](const FTunerChangeProposal& Proposal, const FTunerStatDesc&)
		{
			Seen = Proposal.Grounding;
			return false;
		});
	TestTrue(TEXT("Rejected by fake approver"), Result.HasError());
	TestTrue(TEXT("Approver saw sources"), Seen.Contains(TEXT("근거:")) && Seen.Contains(AimChunk));
	TestTrue(TEXT("Approver saw spec check"), Seen.Contains(TEXT("제원 표")));
	TOptional<FTunerChangeProposal> Stored = LyraTuner::FindProposal(P.GetValue().Id);
	TestTrue(TEXT("Proposal rejected"), Stored.IsSet() && Stored->State == ETunerProposalState::Rejected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerSpecWarningTest, "LyraTuner.Docs.SpecWarning", LyraTunerSourcesTest::Flags)

bool FTunerSpecWarningTest::RunTest(const FString& Parameters)
{
	using namespace LyraTunerSourcesTest;

	// 조준 배율을 올리면 10발째 조준 퍼짐이 더 커져 제원 표 위반. 그래도 변경안은 만든다.
	TValueOrError<FTunerChangeProposal, FString> Worse = LyraTuner::ProposeChange(RifleAim, 0.75, TEXT("위반 확인"));
	if (!TestFalse(TEXT("Violating proposal still created"), Worse.HasError()))
	{
		AddError(Worse.GetError());
		return false;
	}
	const FTunerChangeProposal& W = Worse.GetValue();
	TestTrue(TEXT("State Proposed"), W.State == ETunerProposalState::Proposed);
	TestTrue(TEXT("bSpecWarning"), W.bSpecWarning);
	const FTunerSpecCheck* Aim = FindCheck(W, TEXT("vk30-spread-aim-10"));
	if (TestNotNull(TEXT("Aim target checked"), Aim))
	{
		TestTrue(TEXT("Aim checked"), Aim->bChecked);
		TestFalse(TEXT("Aim violates after"), Aim->bPassAfter);
		TestTrue(TEXT("Aim warning"), Aim->bWarning);
		TestTrue(TEXT("After > Before"), Aim->After > Aim->Before);
		TestEqual(TEXT("Note: violated before too"), Aim->Note, FString(TEXT("변경 전에도 위반")));
		TestEqual(TEXT("Target value"), Aim->Target, 2.5, 1e-9);
	}
	// 조준 배율은 비조준 최대 퍼짐을 바꾸지 않는다: 기존 위반이지만 경고 아님(plan-check R1).
	const FTunerSpecCheck* Hip = FindCheck(W, TEXT("vk30-maxspread-hip-30"));
	if (TestNotNull(TEXT("Hip target checked"), Hip))
	{
		TestFalse(TEXT("Hip violates"), Hip->bPassAfter);
		TestFalse(TEXT("Hip not a warning"), Hip->bWarning);
		TestEqual(TEXT("Hip note"), Hip->Note, FString(TEXT("변경 전후 같음(기존 위반)")));
	}
	TestNull(TEXT("Spread stat does not check TTK"), FindCheck(W, TEXT("vk30-ttk-20m-body")));
	TestTrue(TEXT("Grounding shows warning"), W.Grounding.Contains(TEXT("[경고]")));
	Discard(W);

	// 데미지를 낮추면 20m 처치 발 수 9 -> 10 이상: 위반 경고.
	TValueOrError<FTunerChangeProposal, FString> Weak = LyraTuner::ProposeChange(RifleDamage, 10.0, TEXT("위반 확인"));
	if (TestFalse(TEXT("Damage proposal created"), Weak.HasError()))
	{
		const FTunerSpecCheck* Ttk = FindCheck(Weak.GetValue(), TEXT("vk30-ttk-20m-body"));
		TestTrue(TEXT("TTK warning"), Ttk && Ttk->bChecked && Ttk->bWarning && Ttk->Note == TEXT("이 변경으로 위반"));
		TestNull(TEXT("Damage does not check spread"), FindCheck(Weak.GetValue(), TEXT("vk30-spread-aim-10")));
		Discard(Weak.GetValue());
	}
	else
	{
		AddError(Weak.GetError());
	}

	// 대응 없는 경우: 제원 표 없음 / 무기 행 없음 -> 검사 안 함 한 줄.
	const TArray<FTunerSpecCheck> NoDocs = LyraTuner::Grounding::CheckSpecs(nullptr, RifleAim, 0.65, 0.75);
	TestTrue(TEXT("No docs -> unchecked"), NoDocs.Num() == 1 && !NoDocs[0].bChecked && !NoDocs[0].bWarning);
	const FTunerDesignDocs EmptyDocs{};
	const TArray<FTunerSpecCheck> NoRow = LyraTuner::Grounding::CheckSpecs(&EmptyDocs, RifleAim, 0.65, 0.75);
	TestTrue(TEXT("No weapon row -> unchecked"), NoRow.Num() == 1 && !NoRow[0].bChecked && NoRow[0].Note.Contains(TEXT("행 없음")));
	const TArray<FTunerSpecCheck> Unknown = LyraTuner::Grounding::CheckSpecs(TEXT("No.Such.Stat"), 1.0, 2.0);
	TestTrue(TEXT("Unknown stat -> unchecked"), Unknown.Num() == 1 && !Unknown[0].bChecked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsToolsTest, "LyraTuner.Docs.Tools", LyraTunerSourcesTest::Flags)

/** MCP SearchDesignDocs·GetWeaponSpecSheet가 부르는 함수의 실패 경로. */
bool FTunerDocsToolsTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Spec sheet: unknown weapon"), LyraTuner::Grounding::GetWeaponSpecSheet(TEXT("ZZ-99")).HasError());
	TValueOrError<FTunerWeaponSpec, FString> Vk = LyraTuner::Grounding::GetWeaponSpecSheet(TEXT("VK-30"));
	if (TestFalse(TEXT("Spec sheet VK-30"), Vk.HasError()))
	{
		TestEqual(TEXT("VK-30 targets"), Vk.GetValue().Targets.Num(), 5);
		TestEqual(TEXT("VK-30 = Rifle"), Vk.GetValue().LyraWeapon, FString(TEXT("Rifle")));
		const FTunerSpecTarget* Aim = Vk.GetValue().Targets.FindByPredicate([](const FTunerSpecTarget& T) { return T.Id == TEXT("vk30-spread-aim-10"); });
		TestTrue(TEXT("UPROPERTY sim_current mirrors TOptional"), Aim && Aim->bHasSimCurrent && Aim->SimCurrent.IsSet()
			&& FMath::IsNearlyEqual(Aim->SimCurrentValue, Aim->SimCurrent.GetValue()));
	}
	TestFalse(TEXT("Spec sheet by alias"), LyraTuner::Grounding::GetWeaponSpecSheet(TEXT("라이플")).HasError());

	TestTrue(TEXT("Search: unknown weapon"), LyraTuner::Grounding::SearchDefault(TEXT("정확도 목표"), TEXT("ZZ-99"), 5).HasError());
	TestTrue(TEXT("Search: empty query"), LyraTuner::Grounding::SearchDefault(TEXT("  "), TEXT(""), 5).HasError());

	TValueOrError<FTunerDocSearchResult, FString> NoMatch = LyraTuner::Grounding::SearchDefault(TEXT("서버 틱레이트 최적화 가이드"), TEXT(""), 5);
	if (TestFalse(TEXT("NoMatch search ok"), NoMatch.HasError()))
	{
		TestTrue(TEXT("NoMatch flagged"), NoMatch.GetValue().bNoMatch);
		TestEqual(TEXT("NoMatch hits empty"), NoMatch.GetValue().Hits.Num(), 0);
	}

	TValueOrError<FTunerDocSearchResult, FString> Hit = LyraTuner::Grounding::SearchDefault(TEXT("VK-30 조준 정확도 목표"), TEXT("VK-30"), 5);
	if (TestFalse(TEXT("Search VK-30"), Hit.HasError()))
	{
		TestFalse(TEXT("Has hits"), Hit.GetValue().bNoMatch || Hit.GetValue().Hits.IsEmpty());
		TestTrue(TEXT("Answer chunk in top 5"), Hit.GetValue().Hits.ContainsByPredicate(
			[](const FTunerDocHit& H) { return H.ChunkId == LyraTunerSourcesTest::AimChunk; }));
	}
	return true;
}

#endif

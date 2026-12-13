#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TunerDesignDocs.h"
#include "TunerSuggest.h"
#include "TunerTargetSearch.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace LyraTunerDesignDocsTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** 기본 자료를 읽는다. 실패하면 테스트 오류로 남기고 false. */
	bool LoadDocs(FAutomationTestBase& Test, TOptional<FTunerDesignDocs>& Out)
	{
		TValueOrError<FTunerDesignDocs, FString> Loaded = FTunerDesignDocs::LoadDefault();
		if (Loaded.HasError())
		{
			Test.AddError(Loaded.GetError());
			return false;
		}
		Out.Emplace(Loaded.StealValue());
		return true;
	}

	TSharedPtr<FJsonObject> LoadRetrieval(FAutomationTestBase& Test)
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *FTunerDesignDocs::GetDefaultRetrievalPath())
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			Test.AddError(TEXT("retrieval.json을 읽지 못함"));
			return nullptr;
		}
		return Root;
	}
}

// 앞머리(한국어 키)와 청크 규칙. 문자열 하나로 확인한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsParseTest, "LyraTuner.Docs.Parse", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsParseTest::RunTest(const FString& Parameters)
{
	const FString Sample =
		TEXT("---\r\nid: sample-doc\r\n종류: 설정서\r\n날짜: 2026-10-12\r\n무기: VK-30\r\n상태: current\r\n가상: true\r\n---\r\n")
		TEXT("# 샘플 문서\r\n\r\n## 개요\r\n첫 줄.\r\n둘째 줄.\r\n\r\n## 정확도 목표\r\n10발째 퍼짐은 2.5도 이하.\r\n");

	FTunerDocMeta Meta;
	TArray<FTunerDocChunk> Chunks;
	TValueOrError<void, FString> Parsed = FTunerDesignDocs::ParseDocument(Sample, Meta, Chunks);
	if (!TestFalse(TEXT("Parse ok"), Parsed.HasError()))
	{
		AddError(Parsed.GetError());
		return false;
	}
	TestEqual(TEXT("id"), Meta.Id, FString(TEXT("sample-doc")));
	TestEqual(TEXT("종류"), Meta.Kind, FString(TEXT("설정서")));
	TestEqual(TEXT("날짜"), Meta.Date, FString(TEXT("2026-10-12")));
	TestEqual(TEXT("무기"), Meta.Weapon, FString(TEXT("VK-30")));
	TestEqual(TEXT("상태"), Meta.Status, FString(TEXT("current")));
	TestTrue(TEXT("가상"), Meta.bFictional);
	TestEqual(TEXT("제목"), Meta.Title, FString(TEXT("샘플 문서")));

	// `# ` 제목과 앞머리는 청크가 아니고, `## `마다 하나, 번호는 1부터
	if (TestEqual(TEXT("chunk count"), Chunks.Num(), 2))
	{
		TestEqual(TEXT("chunk 1 id"), Chunks[0].ChunkId, FString(TEXT("sample-doc#1")));
		TestEqual(TEXT("chunk 1 heading"), Chunks[0].Heading, FString(TEXT("개요")));
		TestEqual(TEXT("chunk 1 text joined"), Chunks[0].Text, FString(TEXT("첫 줄. 둘째 줄.")));
		TestEqual(TEXT("chunk 2 id"), Chunks[1].ChunkId, FString(TEXT("sample-doc#2")));
		TestEqual(TEXT("chunk 2 index"), Chunks[1].Index, 2);
	}

	// 앞머리 없음, 필수 키 없음은 오류
	TestTrue(TEXT("No front matter"), FTunerDesignDocs::ParseDocument(TEXT("# 제목\n## 소제목\n본문\n"), Meta, Chunks).HasError());
	TValueOrError<void, FString> NoStatus = FTunerDesignDocs::ParseDocument(TEXT("---\nid: x\n종류: 설정서\n날짜: 2026-01-01\n무기: 공통\n---\n## a\nb\n"), Meta, Chunks);
	TestTrue(TEXT("Missing 상태 rejected"), NoStatus.HasError() && NoStatus.GetError().Contains(TEXT("상태")));
	return true;
}

// 실제 자료 20개 문서, 61개 청크(v0.6 S6: rv6-design-spec 3청크 추가).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsChunkTest, "LyraTuner.Docs.Chunk", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsChunkTest::RunTest(const FString& Parameters)
{
	TOptional<FTunerDesignDocs> Docs;
	if (!LyraTunerDesignDocsTest::LoadDocs(*this, Docs))
	{
		return false;
	}
	TestEqual(TEXT("doc count"), Docs->GetDocs().Num(), 20);
	TestEqual(TEXT("chunk count"), Docs->GetChunks().Num(), 61);

	for (const FTunerDocMeta& Meta : Docs->GetDocs())
	{
		TestTrue(FString::Printf(TEXT("%s 가상"), *Meta.Id), Meta.bFictional);
		TestTrue(FString::Printf(TEXT("%s 상태"), *Meta.Id), Meta.Status == TEXT("current") || Meta.Status == TEXT("superseded"));
		TestFalse(FString::Printf(TEXT("%s 제목"), *Meta.Id), Meta.Title.IsEmpty());
	}
	for (const FTunerDocChunk& Chunk : Docs->GetChunks())
	{
		TestFalse(FString::Printf(TEXT("%s 문단"), *Chunk.ChunkId), Chunk.Text.IsEmpty());
	}

	const FTunerDocChunk* Accuracy = Docs->FindChunk(TEXT("vk30-design-spec-v2#2"));
	if (TestNotNull(TEXT("vk30-design-spec-v2#2"), Accuracy))
	{
		TestEqual(TEXT("heading"), Accuracy->Heading, FString(TEXT("정확도 목표")));
		TestTrue(TEXT("text has 2.5도"), Accuracy->Text.Contains(TEXT("2.5도")));
	}
	const FTunerDocMeta* Q1 = Docs->FindDoc(TEXT("balance-guide-2026q1"));
	if (TestNotNull(TEXT("q1 guide"), Q1))
	{
		TestEqual(TEXT("superseded"), Q1->Status, FString(TEXT("superseded")));
	}
	TestNull(TEXT("no chunk #0"), Docs->FindChunk(TEXT("vk30-design-spec-v2#0")));
	return true;
}

// 토큰화. 엔진 단어 분리기와 비교해 조사 처리 차이를 확인한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsTokenizeTest, "LyraTuner.Docs.Tokenize", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsTokenizeTest::RunTest(const FString& Parameters)
{
	const FString Text = TEXT("VK-30 조준 연사 10발째 퍼짐은 2.5도 이하로 한다. HX12, v0.7");
	const TArray<FString> Ours = FTunerDesignDocs::Tokenize(Text);
	AddInfo(FString::Printf(TEXT("Tokenize: %s"), *FString::Join(Ours, TEXT(" | "))));

	TestTrue(TEXT("VK-30 -> vk30"), Ours.Contains(TEXT("vk30")));
	TestTrue(TEXT("HX12 -> hx12"), Ours.Contains(TEXT("hx12")));
	TestTrue(TEXT("decimal kept"), Ours.Contains(TEXT("2.5")));
	TestTrue(TEXT("version kept"), Ours.Contains(TEXT("v0.7")));
	TestTrue(TEXT("digits split from hangul"), Ours.Contains(TEXT("10")) && Ours.Contains(TEXT("발째")));
	TestTrue(TEXT("eojeol kept"), Ours.Contains(TEXT("퍼짐은")));
	TestTrue(TEXT("bigram strips particle"), Ours.Contains(TEXT("퍼짐")) && Ours.Contains(TEXT("짐은")));
	TestFalse(TEXT("no punctuation"), Ours.Contains(TEXT(".")) || Ours.Contains(TEXT(",")));

	// 엔진 FBreakIterator 단어 분리: 어절 경계만 주고 조사를 떼지 않는다 -> "퍼짐"으로는 일치하지 않는다.
	const TArray<FString> Engine = FTunerDesignDocs::TokenizeWithBreakIterator(Text);
	AddInfo(FString::Printf(TEXT("BreakIterator: %s"), *FString::Join(Engine, TEXT(" | "))));
	TestTrue(TEXT("engine keeps 퍼짐은"), Engine.Contains(TEXT("퍼짐은")));
	TestFalse(TEXT("engine has no 퍼짐"), Engine.Contains(TEXT("퍼짐")));

	// 질의 "퍼짐이"는 바이그램 "퍼짐"으로 본문 "퍼짐은"과 만난다.
	const TArray<FString> Query = FTunerDesignDocs::Tokenize(TEXT("퍼짐이"));
	TestTrue(TEXT("query bigram meets doc bigram"), Query.Contains(TEXT("퍼짐")));

	TestEqual(TEXT("NormalizeKey"), FTunerDesignDocs::NormalizeKey(TEXT(" VK-30 ")), FString(TEXT("vk30")));
	return true;
}

// NoMatch, 무기 필터, 없는 무기.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsNoMatchTest, "LyraTuner.Docs.NoMatch", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsNoMatchTest::RunTest(const FString& Parameters)
{
	TOptional<FTunerDesignDocs> Docs;
	if (!LyraTunerDesignDocsTest::LoadDocs(*this, Docs))
	{
		return false;
	}

	// 코드 상수와 retrieval.json 기록값이 같아야 한다
	if (TSharedPtr<FJsonObject> Root = LyraTunerDesignDocsTest::LoadRetrieval(*this))
	{
		double Recorded = -1.0;
		TestTrue(TEXT("nomatch_score_min recorded"), Root->TryGetNumberField(TEXT("nomatch_score_min"), Recorded));
		TestEqual(TEXT("nomatch_score_min == DefaultNoMatchMin"), Recorded, FTunerDesignDocs::DefaultNoMatchMin, 1e-9);
	}

	TValueOrError<FTunerDocSearchResult, FString> Off = Docs->Search(TEXT("점프 높이를 조절하는 방법"), FString(), 5);
	if (TestFalse(TEXT("off-topic ok"), Off.HasError()))
	{
		TestTrue(TEXT("off-topic NoMatch"), Off.GetValue().bNoMatch);
		TestEqual(TEXT("off-topic empty"), Off.GetValue().Hits.Num(), 0);
		AddInfo(FString::Printf(TEXT("off-topic top relevance %.3f"), Off.GetValue().TopRelevance));
	}

	TValueOrError<FTunerDocSearchResult, FString> On = Docs->Search(TEXT("VK-30 조준 사격 10발째 퍼짐 목표"), TEXT("VK-30"), 5);
	if (TestFalse(TEXT("on-topic ok"), On.HasError()))
	{
		const FTunerDocSearchResult& R = On.GetValue();
		TestFalse(TEXT("on-topic not NoMatch"), R.bNoMatch);
		TestTrue(TEXT("on-topic hits"), R.Hits.Num() > 0 && R.Hits.Num() <= 5);
		TestEqual(TEXT("weapon resolved"), R.WeaponId, FString(TEXT("VK-30")));
		if (R.Hits.Num() > 0)
		{
			const FTunerDocHit& Top = R.Hits[0];
			TestFalse(TEXT("hit fields"), Top.DocTitle.IsEmpty() || Top.Kind.IsEmpty() || Top.Date.IsEmpty() || Top.Status.IsEmpty() || Top.Text.IsEmpty());
			TestTrue(TEXT("score > 0"), Top.Score > 0.0 && Top.Relevance >= FTunerDesignDocs::DefaultNoMatchMin);
		}
	}

	// 무기 필터: HX-12로 찾으면 VK-30 문서는 나오지 않는다(공통은 나옴). 별칭 "권총"도 같다.
	TValueOrError<FTunerDocSearchResult, FString> Pistol = Docs->Search(TEXT("처치 발수 기준"), TEXT("권총"), 20);
	if (TestFalse(TEXT("pistol ok"), Pistol.HasError()))
	{
		TestEqual(TEXT("alias resolved"), Pistol.GetValue().WeaponId, FString(TEXT("HX-12")));
		for (const FTunerDocHit& Hit : Pistol.GetValue().Hits)
		{
			TestTrue(FString::Printf(TEXT("%s weapon filter"), *Hit.ChunkId), Hit.Weapon == TEXT("HX-12") || Hit.Weapon == TEXT("공통"));
		}
	}

	// 동의어(v0.7 S6): "반동"은 연사 퍼짐이 아니라 반동 자체로 매핑. "총구 튐"은 "반동"으로 확장(가중치 낮게).
	TValueOrError<FTunerDocSearchResult, FString> Recoil = Docs->Search(TEXT("반동"), FString(), 5);
	if (TestFalse(TEXT("recoil ok"), Recoil.HasError()))
	{
		TestNull(TEXT("recoil no longer expands to spread"), Recoil.GetValue().QueryTerms.Find(TEXT("연사")));
		const double* Self = Recoil.GetValue().QueryTerms.Find(TEXT("반동"));
		TestTrue(TEXT("recoil term at full weight"), Self && *Self > FTunerDesignDocs::SynonymWeight);
	}
	TValueOrError<FTunerDocSearchResult, FString> Muzzle = Docs->Search(TEXT("총구 튐"), FString(), 5);
	if (TestFalse(TEXT("muzzle ok"), Muzzle.HasError()))
	{
		const double* Expanded = Muzzle.GetValue().QueryTerms.Find(TEXT("반동"));
		TestTrue(TEXT("synonym expanded with lower weight"), Expanded && *Expanded == FTunerDesignDocs::SynonymWeight);
		TestNull(TEXT("muzzle no longer expands to spread"), Muzzle.GetValue().QueryTerms.Find(TEXT("연사")));
	}

	// 제원 표에 없는 무기, 빈 질의는 오류
	TValueOrError<FTunerDocSearchResult, FString> Unknown = Docs->Search(TEXT("퍼짐"), TEXT("샷건"), 5);
	TestTrue(TEXT("unknown weapon rejected with list"), Unknown.HasError() && Unknown.GetError().Contains(TEXT("VK-30")));
	TestTrue(TEXT("empty query rejected"), Docs->Search(TEXT("  "), FString(), 5).HasError());
	return true;
}

// 제원 표 조회와 출처 id.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsSpecTest, "LyraTuner.Docs.Spec", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsSpecTest::RunTest(const FString& Parameters)
{
	TOptional<FTunerDesignDocs> Docs;
	if (!LyraTunerDesignDocsTest::LoadDocs(*this, Docs))
	{
		return false;
	}

	for (const TCHAR* Key : { TEXT("VK-30"), TEXT("vk30"), TEXT("라이플"), TEXT("돌격소총"), TEXT("Rifle") })
	{
		const FTunerWeaponSpec* Spec = Docs->FindWeaponSpec(Key);
		TestTrue(FString::Printf(TEXT("%s -> VK-30"), Key), Spec && Spec->Id == TEXT("VK-30"));
	}
	for (const TCHAR* Key : { TEXT("HX-12"), TEXT("hx 12"), TEXT("권총"), TEXT("Pistol") })
	{
		const FTunerWeaponSpec* Spec = Docs->FindWeaponSpec(Key);
		TestTrue(FString::Printf(TEXT("%s -> HX-12"), Key), Spec && Spec->Id == TEXT("HX-12"));
	}
	TestNull(TEXT("샷건 없음"), Docs->FindWeaponSpec(TEXT("샷건")));
	TestNull(TEXT("빈 문자열"), Docs->FindWeaponSpec(TEXT("")));

	const FTunerWeaponSpec* Rifle = Docs->FindWeaponSpec(TEXT("VK-30"));
	if (TestNotNull(TEXT("VK-30"), Rifle))
	{
		TestEqual(TEXT("VK-30 lyra"), Rifle->LyraWeapon, FString(TEXT("Rifle")));
		TestEqual(TEXT("VK-30 targets"), Rifle->Targets.Num(), 5);
		const FTunerSpecTarget* Aim = Rifle->Targets.FindByPredicate([](const FTunerSpecTarget& T) { return T.Id == TEXT("vk30-spread-aim-10"); });
		if (TestNotNull(TEXT("vk30-spread-aim-10"), Aim))
		{
			TestEqual(TEXT("metric"), Aim->Metric, FString(TEXT("SpreadAtShot")));
			TestEqual(TEXT("value"), Aim->Value, 2.5);
			TestEqual(TEXT("shot_index"), Aim->Condition.FindRef(TEXT("shot_index")), 10.0);
			TestEqual(TEXT("aiming"), Aim->Condition.FindRef(TEXT("aiming")), 1.0);
		}
	}
	const FTunerWeaponSpec* Pistol = Docs->FindWeaponSpec(TEXT("HX-12"));
	if (TestNotNull(TEXT("HX-12"), Pistol))
	{
		TestEqual(TEXT("HX-12 targets"), Pistol->Targets.Num(), 4);
	}

	// 제원 표의 출처는 모두 있는 문서여야 한다(S3 SourceIds 검사와 같은 함수)
	for (const FTunerWeaponSpec& Spec : Docs->GetWeaponSpecs())
	{
		for (const FTunerSpecTarget& Target : Spec.Targets)
		{
			TestTrue(FString::Printf(TEXT("%s has sources"), *Target.Id), Target.Sources.Num() > 0);
			for (const FString& Source : Target.Sources)
			{
				TestTrue(FString::Printf(TEXT("%s source %s exists"), *Target.Id, *Source), Docs->HasSource(Source));
			}
		}
	}
	TestTrue(TEXT("chunk id source"), Docs->HasSource(TEXT("vk30-design-spec-v2#2")));
	TestFalse(TEXT("missing chunk source"), Docs->HasSource(TEXT("vk30-design-spec-v2#9")));
	TestFalse(TEXT("made-up source"), Docs->HasSource(TEXT("vk30-design-spec-v3")));
	return true;
}

// L1 검색 평가: retrieval.json의 Recall@5, MRR, NoMatch 정확도.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsRetrievalTest, "LyraTuner.Docs.Retrieval", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsRetrievalTest::RunTest(const FString& Parameters)
{
	// S2 기준값. 결과: Recall@5 1.00, MRR 0.785(Python 사전 실험과 같아야 함). v0.6 rv6 문서 추가 뒤 MRR 0.811,
	// v0.7 S6 반동 직접 매핑(동의어·문서 2개) 전후 같음(Recall@5 1.000, MRR 0.811, NoMatch 24/24). 문서가 바뀌면 여기서 먼저 깨진다.
	constexpr double MinRecallAt5 = 0.95;
	constexpr double MinMRR = 0.75;
	constexpr int32 K = 5;

	TOptional<FTunerDesignDocs> Docs;
	if (!LyraTunerDesignDocsTest::LoadDocs(*this, Docs))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Root = LyraTunerDesignDocsTest::LoadRetrieval(*this);
	const TArray<TSharedPtr<FJsonValue>>* Queries = nullptr;
	if (!Root || !Root->TryGetArrayField(TEXT("queries"), Queries))
	{
		AddError(TEXT("queries 배열 없음"));
		return false;
	}

	int32 Positive = 0;
	int32 Hit = 0;
	double ReciprocalSum = 0.0;
	int32 NoMatchCorrect = 0;
	double MinPositiveTop = 1.0;
	double MaxNegativeTop = 0.0;

	for (const TSharedPtr<FJsonValue>& Value : *Queries)
	{
		const TSharedPtr<FJsonObject> Q = Value->AsObject();
		const FString Id = Q->GetStringField(TEXT("id"));
		const FString Query = Q->GetStringField(TEXT("query"));
		FString Weapon;
		Q->TryGetStringField(TEXT("weapon"), Weapon);
		const bool bExpectNoMatch = Q->GetBoolField(TEXT("expect_nomatch"));
		TArray<FString> Relevant;
		for (const TSharedPtr<FJsonValue>& R : Q->GetArrayField(TEXT("relevant")))
		{
			Relevant.Add(R->AsString());
			TestTrue(FString::Printf(TEXT("%s relevant %s exists"), *Id, *R->AsString()), Docs->HasSource(R->AsString()));
		}

		TValueOrError<FTunerDocSearchResult, FString> Searched = Docs->Search(Query, Weapon, K);
		if (Searched.HasError())
		{
			AddError(FString::Printf(TEXT("%s: %s"), *Id, *Searched.GetError()));
			continue;
		}
		const FTunerDocSearchResult& R = Searched.GetValue();
		NoMatchCorrect += (R.bNoMatch == bExpectNoMatch) ? 1 : 0;

		TArray<FString> Ids;
		for (const FTunerDocHit& H : R.Hits)
		{
			Ids.Add(H.ChunkId);
		}
		if (bExpectNoMatch)
		{
			MaxNegativeTop = FMath::Max(MaxNegativeTop, R.TopRelevance);
			AddInfo(FString::Printf(TEXT("%s NoMatch=%d top=%.3f"), *Id, R.bNoMatch ? 1 : 0, R.TopRelevance));
			continue;
		}

		++Positive;
		MinPositiveTop = FMath::Min(MinPositiveTop, R.TopRelevance);
		int32 Rank = 0;
		for (int32 i = 0; i < Ids.Num(); ++i)
		{
			if (Relevant.Contains(Ids[i]))
			{
				Rank = i + 1;
				break;
			}
		}
		Hit += Rank > 0 ? 1 : 0;
		ReciprocalSum += Rank > 0 ? 1.0 / Rank : 0.0;
		AddInfo(FString::Printf(TEXT("%s rank=%d top=%.3f [%s]"), *Id, Rank, R.TopRelevance, *FString::Join(Ids, TEXT(", "))));
	}

	if (!TestTrue(TEXT("has positive queries"), Positive > 0))
	{
		return false;
	}
	const double Recall = double(Hit) / Positive;
	const double MRR = ReciprocalSum / Positive;
	AddInfo(FString::Printf(TEXT("Recall@%d=%.3f MRR=%.3f NoMatch %d/%d, 정규화 점수 정답 최저 %.3f / NoMatch 최고 %.3f (기준 %.3f)"),
		K, Recall, MRR, NoMatchCorrect, Queries->Num(), MinPositiveTop, MaxNegativeTop, FTunerDesignDocs::DefaultNoMatchMin));

	TestTrue(FString::Printf(TEXT("Recall@5 %.3f >= %.2f"), Recall, MinRecallAt5), Recall >= MinRecallAt5);
	TestTrue(FString::Printf(TEXT("MRR %.3f >= %.2f"), MRR, MinMRR), MRR >= MinMRR);
	TestEqual(TEXT("NoMatch accuracy (all queries)"), NoMatchCorrect, Queries->Num());
	return true;
}

// 제원 표의 퍼짐·회복 현재값을 시뮬레이터로 계산한다. sim_basis가 simulated·measured면 표 값과 같아야 한다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerDocsSpecSimTest, "LyraTuner.Docs.SpecSim", LyraTunerDesignDocsTest::Flags)

bool FTunerDocsSpecSimTest::RunTest(const FString& Parameters)
{
	TOptional<FTunerDesignDocs> Docs;
	if (!LyraTunerDesignDocsTest::LoadDocs(*this, Docs))
	{
		return false;
	}

	int32 Checked = 0;
	for (const FTunerWeaponSpec& Weapon : Docs->GetWeaponSpecs())
	{
		for (const FTunerSpecTarget& Target : Weapon.Targets)
		{
			FTunerTargetSpec Spec;
			if (Target.Metric == TEXT("SpreadAtShot"))
			{
				Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
				Spec.ShotIndex = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_index")));
				Spec.Scenario.ShotCount = Spec.ShotIndex;
			}
			else if (Target.Metric == TEXT("MaxSpread"))
			{
				Spec.Metric = ETunerSpreadMetric::MaxSpread;
				Spec.Scenario.ShotCount = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_count")));
			}
			else if (Target.Metric == TEXT("RecoveryTime"))
			{
				Spec.Metric = ETunerSpreadMetric::RecoveryTime;
				Spec.Scenario.ShotCount = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_count")));
			}
			else
			{
				continue; // 처치 발수·탄창은 시뮬레이터 지표가 아님
			}
			Spec.Scenario.bAiming = Target.Condition.FindRef(TEXT("aiming")) != 0.0;
			Spec.Scenario.bStandingStill = Target.Condition.FindRef(TEXT("standing_still")) != 0.0;
			Spec.Compare = ETunerCompare::LessEqual;
			Spec.Target = Target.Value;

			TValueOrError<FTunerSimReport, FString> Sim = LyraTuner::Suggest::SimulateWeapon(FName(*Weapon.LyraWeapon), Spec.Scenario);
			if (Sim.HasError())
			{
				AddError(FString::Printf(TEXT("%s: %s"), *Target.Id, *Sim.GetError()));
				continue;
			}
			const FTunerMetricEval Eval = LyraTuner::Search::EvaluateMetric(Sim.GetValue().Result, Spec);
			if (!TestTrue(FString::Printf(TEXT("%s metric valid"), *Target.Id), Eval.bValid))
			{
				continue;
			}
			++Checked;
			AddInfo(FString::Printf(TEXT("%s (%s) sim=%.4f target %s %.3f -> %s, table=%s (%s)"),
				*Target.Id, *Weapon.LyraWeapon, Eval.Value, *Target.Compare, Target.Value, Eval.bPass ? TEXT("pass") : TEXT("violate"),
				Target.SimCurrent.IsSet() ? *FString::SanitizeFloat(Target.SimCurrent.GetValue()) : TEXT("null"), *Target.SimBasis));

			if (Target.SimBasis == TEXT("simulated") || Target.SimBasis == TEXT("measured"))
			{
				if (TestTrue(FString::Printf(TEXT("%s sim_current set"), *Target.Id), Target.SimCurrent.IsSet()))
				{
					TestEqual(FString::Printf(TEXT("%s sim_current matches sim"), *Target.Id), Eval.Value, Target.SimCurrent.GetValue(), 0.01);
				}
			}
		}
	}
	TestEqual(TEXT("spread/recovery targets checked"), Checked, 5);
	return true;
}

#endif

#include "TunerDesignDocs.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/BreakIterator.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerDesignDocs)

// 근거(UE 5.8):
// - FBreakIterator::CreateWordBreakIterator: Engine/Source/Runtime/Core/Public/Internationalization/BreakIterator.h:18
//   ICU 구현의 MoveToNext는 끝에서 icu DONE(-1)을 변환해 돌려준다: Core/Private/Internationalization/ICUBreakIterator.cpp:132
// - IFileManager::FindFiles(FoundFiles, Directory, FileExtension): Core/Public/HAL/FileManager.h:143
// - FFileHelper::LoadFileToString: Core/Public/Misc/FileHelper.h:130

namespace LyraTunerDesignDocs
{
	bool IsHangulSyllable(TCHAR C)
	{
		return C >= 0xAC00 && C <= 0xD7A3;
	}

	bool IsAsciiAlnum(TCHAR C)
	{
		return (C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('0') && C <= TEXT('9'));
	}

	bool IsAsciiDigit(TCHAR C)
	{
		return C >= TEXT('0') && C <= TEXT('9');
	}

	/** 영문 대문자만 소문자로. 한글은 그대로. */
	FString LowerAscii(const FString& Text)
	{
		FString Out = Text;
		for (TCHAR& C : Out)
		{
			if (C >= TEXT('A') && C <= TEXT('Z'))
			{
				C = C - TEXT('A') + TEXT('a');
			}
		}
		return Out;
	}

	TValueOrError<TSharedPtr<FJsonObject>, FString> ReadJsonFile(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return MakeError(FString::Printf(TEXT("파일을 읽지 못함: %s"), *Path));
		}
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			return MakeError(FString::Printf(TEXT("JSON 파싱 실패: %s"), *Path));
		}
		return MakeValue(Root);
	}

	TArray<FString> ReadStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		TArray<FString> Out;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Object->TryGetArrayField(Field, Items))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				FString Value;
				if (Item.IsValid() && Item->TryGetString(Value))
				{
					Out.Add(Value);
				}
			}
		}
		return Out;
	}
}

FString FTunerDesignDocs::GetDefaultDir()
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("LyraTuner"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("DesignDocs")) : FString();
}

FString FTunerDesignDocs::GetDefaultRetrievalPath()
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("LyraTuner"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Eval"), TEXT("retrieval.json")) : FString();
}

TValueOrError<FTunerDesignDocs, FString> FTunerDesignDocs::LoadDefault()
{
	const FString Dir = GetDefaultDir();
	if (Dir.IsEmpty())
	{
		return MakeError(TEXT("LyraTuner 플러그인 경로를 찾지 못함"));
	}
	return LoadFromDir(Dir);
}

TValueOrError<FTunerDesignDocs, FString> FTunerDesignDocs::LoadFromDir(const FString& Dir)
{
	FTunerDesignDocs Result;

	// 문서: 파일 이름 순으로 읽어 청크 순서를 고정한다.
	const FString DocsDir = FPaths::Combine(Dir, TEXT("docs"));
	TArray<FString> FileNames;
	IFileManager::Get().FindFiles(FileNames, *DocsDir, TEXT("md"));
	FileNames.Sort();
	if (FileNames.IsEmpty())
	{
		return MakeError(FString::Printf(TEXT("문서가 없음: %s"), *DocsDir));
	}

	for (const FString& FileName : FileNames)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(DocsDir, FileName)))
		{
			return MakeError(FString::Printf(TEXT("문서를 읽지 못함: %s"), *FileName));
		}
		FTunerDocMeta Meta;
		TArray<FTunerDocChunk> DocChunks;
		TValueOrError<void, FString> Parsed = ParseDocument(Text, Meta, DocChunks);
		if (Parsed.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), *FileName, *Parsed.GetError()));
		}
		if (Meta.Id != FPaths::GetBaseFilename(FileName))
		{
			return MakeError(FString::Printf(TEXT("%s: 앞머리 id(%s)가 파일 이름과 다름"), *FileName, *Meta.Id));
		}
		if (Result.DocIndexById.Contains(Meta.Id))
		{
			return MakeError(FString::Printf(TEXT("문서 id 중복: %s"), *Meta.Id));
		}

		const int32 DocIndex = Result.Docs.Add(Meta);
		Result.DocIndexById.Add(Meta.Id, DocIndex);
		for (FTunerDocChunk& Chunk : DocChunks)
		{
			const int32 ChunkIndex = Result.Chunks.Add(MoveTemp(Chunk));
			Result.ChunkDocIndex.Add(DocIndex);
			Result.ChunkIndexById.Add(Result.Chunks[ChunkIndex].ChunkId, ChunkIndex);
		}
	}

	// 동의어 표·제원 표
	{
		TValueOrError<TSharedPtr<FJsonObject>, FString> Root = LyraTunerDesignDocs::ReadJsonFile(FPaths::Combine(Dir, TEXT("synonyms.json")));
		if (Root.HasError())
		{
			return MakeError(Root.GetError());
		}
		const TArray<TSharedPtr<FJsonValue>>* Groups = nullptr;
		if (!Root.GetValue()->TryGetArrayField(TEXT("groups"), Groups))
		{
			return MakeError(TEXT("synonyms.json: groups 배열 없음"));
		}
		for (const TSharedPtr<FJsonValue>& GroupValue : *Groups)
		{
			const TSharedPtr<FJsonObject>* Group = nullptr;
			if (!GroupValue.IsValid() || !GroupValue->TryGetObject(Group))
			{
				return MakeError(TEXT("synonyms.json: 그룹이 객체가 아님"));
			}
			TArray<FString> Words;
			FString Canonical;
			if ((*Group)->TryGetStringField(TEXT("canonical"), Canonical))
			{
				Words.Add(Canonical);
			}
			Words.Append(LyraTunerDesignDocs::ReadStringArray(*Group, TEXT("terms")));
			if (Words.Num() >= 2)
			{
				Result.SynonymGroups.Add(MoveTemp(Words));
			}
		}
	}
	{
		TValueOrError<TSharedPtr<FJsonObject>, FString> Root = LyraTunerDesignDocs::ReadJsonFile(FPaths::Combine(Dir, TEXT("specs.json")));
		if (Root.HasError())
		{
			return MakeError(Root.GetError());
		}
		const TArray<TSharedPtr<FJsonValue>>* Weapons = nullptr;
		if (!Root.GetValue()->TryGetArrayField(TEXT("weapons"), Weapons))
		{
			return MakeError(TEXT("specs.json: weapons 배열 없음"));
		}
		for (const TSharedPtr<FJsonValue>& WeaponValue : *Weapons)
		{
			const TSharedPtr<FJsonObject>* WeaponObject = nullptr;
			if (!WeaponValue.IsValid() || !WeaponValue->TryGetObject(WeaponObject))
			{
				return MakeError(TEXT("specs.json: 무기가 객체가 아님"));
			}
			FTunerWeaponSpec Spec;
			if (!(*WeaponObject)->TryGetStringField(TEXT("id"), Spec.Id) || Spec.Id.IsEmpty())
			{
				return MakeError(TEXT("specs.json: 무기 id 없음"));
			}
			(*WeaponObject)->TryGetStringField(TEXT("lyra_weapon"), Spec.LyraWeapon);
			Spec.Aliases = LyraTunerDesignDocs::ReadStringArray(*WeaponObject, TEXT("aliases"));

			const TArray<TSharedPtr<FJsonValue>>* Targets = nullptr;
			if ((*WeaponObject)->TryGetArrayField(TEXT("targets"), Targets))
			{
				for (const TSharedPtr<FJsonValue>& TargetValue : *Targets)
				{
					const TSharedPtr<FJsonObject>* TargetObject = nullptr;
					if (!TargetValue.IsValid() || !TargetValue->TryGetObject(TargetObject))
					{
						return MakeError(FString::Printf(TEXT("specs.json: %s 목표가 객체가 아님"), *Spec.Id));
					}
					const TSharedPtr<FJsonObject>& T = *TargetObject;
					FTunerSpecTarget Target;
					if (!T->TryGetStringField(TEXT("id"), Target.Id)
						|| !T->TryGetStringField(TEXT("metric"), Target.Metric)
						|| !T->TryGetStringField(TEXT("compare"), Target.Compare)
						|| !T->TryGetNumberField(TEXT("value"), Target.Value))
					{
						return MakeError(FString::Printf(TEXT("specs.json: %s 목표에 id·metric·compare·value 중 빠진 것이 있음"), *Spec.Id));
					}
					T->TryGetStringField(TEXT("unit"), Target.Unit);
					T->TryGetStringField(TEXT("sim_basis"), Target.SimBasis);
					T->TryGetStringField(TEXT("note"), Target.Note);
					Target.Sources = LyraTunerDesignDocs::ReadStringArray(T, TEXT("sources"));

					double SimCurrent = 0.0;
					if (T->TryGetNumberField(TEXT("sim_current"), SimCurrent))
					{
						Target.SimCurrent = SimCurrent;
						Target.bHasSimCurrent = true;
						Target.SimCurrentValue = SimCurrent;
					}

					const TSharedPtr<FJsonObject>* Condition = nullptr;
					if (T->TryGetObjectField(TEXT("condition"), Condition))
					{
						for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Condition)->Values)
						{
							if (!Pair.Value.IsValid())
							{
								continue;
							}
							if (Pair.Value->Type == EJson::Boolean)
							{
								Target.Condition.Add(Pair.Key, Pair.Value->AsBool() ? 1.0 : 0.0);
							}
							else if (Pair.Value->Type == EJson::Number)
							{
								Target.Condition.Add(Pair.Key, Pair.Value->AsNumber());
							}
						}
					}
					Spec.Targets.Add(MoveTemp(Target));
				}
			}
			Result.WeaponSpecs.Add(MoveTemp(Spec));
		}
	}

	Result.BuildIndex();
	return MakeValue(MoveTemp(Result));
}

TValueOrError<void, FString> FTunerDesignDocs::ParseDocument(const FString& Markdown, FTunerDocMeta& OutMeta, TArray<FTunerDocChunk>& OutChunks)
{
	OutMeta = FTunerDocMeta();
	OutChunks.Reset();

	TArray<FString> Lines;
	Markdown.ParseIntoArrayLines(Lines, /*InCullEmpty*/ false);

	// 앞머리: 첫 줄 `---`부터 다음 `---`까지 `키: 값`
	int32 LineIndex = 0;
	if (Lines.IsEmpty() || Lines[0].TrimStartAndEnd() != TEXT("---"))
	{
		return MakeError(TEXT("앞머리(---)가 없음"));
	}
	TMap<FString, FString> Front;
	for (LineIndex = 1; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FString Line = Lines[LineIndex].TrimStartAndEnd();
		if (Line == TEXT("---"))
		{
			break;
		}
		FString Key;
		FString Value;
		if (Line.Split(TEXT(":"), &Key, &Value))
		{
			Front.Add(Key.TrimStartAndEnd(), Value.TrimStartAndEnd());
		}
	}
	if (LineIndex >= Lines.Num())
	{
		return MakeError(TEXT("앞머리가 닫히지 않음(---)"));
	}

	static const TCHAR* RequiredKeys[] = { TEXT("id"), TEXT("종류"), TEXT("날짜"), TEXT("무기"), TEXT("상태") };
	for (const TCHAR* Key : RequiredKeys)
	{
		const FString* Value = Front.Find(Key);
		if (!Value || Value->IsEmpty())
		{
			return MakeError(FString::Printf(TEXT("앞머리에 %s 없음"), Key));
		}
	}
	OutMeta.Id = Front[TEXT("id")];
	OutMeta.Kind = Front[TEXT("종류")];
	OutMeta.Date = Front[TEXT("날짜")];
	OutMeta.Weapon = Front[TEXT("무기")];
	OutMeta.Status = Front[TEXT("상태")];
	if (const FString* Fictional = Front.Find(TEXT("가상")))
	{
		OutMeta.bFictional = Fictional->Equals(TEXT("true"), ESearchCase::IgnoreCase);
	}

	// 본문: `# ` 문서 제목, `## ` 청크 시작, 나머지 빈 줄 아닌 줄은 현재 청크 문단(공백으로 이음)
	FTunerDocChunk* Current = nullptr;
	for (++LineIndex; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FString Line = Lines[LineIndex].TrimStartAndEnd();
		if (Line.IsEmpty())
		{
			continue;
		}
		if (Line.StartsWith(TEXT("## ")))
		{
			FTunerDocChunk& Chunk = OutChunks.AddDefaulted_GetRef();
			Chunk.DocId = OutMeta.Id;
			Chunk.Index = OutChunks.Num();
			Chunk.ChunkId = FString::Printf(TEXT("%s#%d"), *OutMeta.Id, Chunk.Index);
			Chunk.Heading = Line.Mid(3).TrimStartAndEnd();
			Current = &Chunk;
		}
		else if (Line.StartsWith(TEXT("# ")))
		{
			OutMeta.Title = Line.Mid(2).TrimStartAndEnd();
		}
		else if (Current)
		{
			if (!Current->Text.IsEmpty())
			{
				Current->Text += TEXT(" ");
			}
			Current->Text += Line;
		}
	}
	return MakeValue();
}

TArray<FString> FTunerDesignDocs::Tokenize(const FString& Text)
{
	using namespace LyraTunerDesignDocs;

	// 소문자 + 영숫자 사이 '-' 제거(VK-30 -> vk30, HX-12 -> hx12)
	const FString Lower = LowerAscii(Text);
	FString S;
	S.Reserve(Lower.Len());
	for (int32 i = 0; i < Lower.Len(); ++i)
	{
		const TCHAR C = Lower[i];
		if (C == TEXT('-') && i > 0 && i + 1 < Lower.Len() && IsAsciiAlnum(Lower[i - 1]) && IsAsciiAlnum(Lower[i + 1]))
		{
			continue;
		}
		S.AppendChar(C);
	}

	TArray<FString> Out;
	int32 i = 0;
	while (i < S.Len())
	{
		const TCHAR C = S[i];
		if (IsAsciiAlnum(C))
		{
			// 영숫자 단어. 뒤에 `.숫자`가 이어지면 소수·버전으로 붙인다(2.5, 1.4)
			int32 End = i;
			while (End < S.Len() && IsAsciiAlnum(S[End]))
			{
				++End;
			}
			while (End + 1 < S.Len() && S[End] == TEXT('.') && IsAsciiDigit(S[End + 1]))
			{
				End += 2;
				while (End < S.Len() && IsAsciiDigit(S[End]))
				{
					++End;
				}
			}
			Out.Add(S.Mid(i, End - i));
			i = End;
		}
		else if (IsHangulSyllable(C))
		{
			// 한글 어절 + 바이그램. 두 글자 어절은 어절과 바이그램이 같아 두 번 들어간다.
			// 이 중복은 일부러 둔다: 빼면 NoMatch 간격이 0.099/0.072 -> 0.078/0.074로 좁아졌다(S2 실험).
			int32 End = i;
			while (End < S.Len() && IsHangulSyllable(S[End]))
			{
				++End;
			}
			const FString Word = S.Mid(i, End - i);
			Out.Add(Word);
			if (Word.Len() >= 2)
			{
				for (int32 j = 0; j + 1 < Word.Len(); ++j)
				{
					Out.Add(Word.Mid(j, 2));
				}
			}
			i = End;
		}
		else
		{
			// 공백·문장부호·그 밖의 문자는 구분자
			++i;
		}
	}
	return Out;
}

TArray<FString> FTunerDesignDocs::TokenizeWithBreakIterator(const FString& Text)
{
	using namespace LyraTunerDesignDocs;

	const FString Lower = LowerAscii(Text);
	TArray<FString> Out;
	TSharedRef<IBreakIterator> Iterator = FBreakIterator::CreateWordBreakIterator();
	Iterator->SetString(Lower);
	int32 Prev = Iterator->ResetToBeginning();
	for (int32 Cur = Iterator->MoveToNext(); Cur != INDEX_NONE && Cur > Prev && Cur <= Lower.Len(); Cur = Iterator->MoveToNext())
	{
		const FString Segment = Lower.Mid(Prev, Cur - Prev);
		Prev = Cur;
		bool bHasWordChar = false;
		for (const TCHAR C : Segment)
		{
			if (IsAsciiAlnum(C) || IsHangulSyllable(C))
			{
				bHasWordChar = true;
				break;
			}
		}
		if (bHasWordChar)
		{
			Out.Add(Segment);
		}
	}
	return Out;
}

FString FTunerDesignDocs::NormalizeKey(const FString& Text)
{
	FString Out;
	for (const TCHAR C : LyraTunerDesignDocs::LowerAscii(Text))
	{
		if (C != TEXT('-') && !FChar::IsWhitespace(C))
		{
			Out.AppendChar(C);
		}
	}
	return Out;
}

void FTunerDesignDocs::BuildIndex()
{
	TermFreqs.Reset();
	ChunkLengths.Reset();
	DocFreq.Reset();

	int64 TotalLength = 0;
	for (int32 ChunkIndex = 0; ChunkIndex < Chunks.Num(); ++ChunkIndex)
	{
		const FTunerDocChunk& Chunk = Chunks[ChunkIndex];
		const FTunerDocMeta& Meta = Docs[ChunkDocIndex[ChunkIndex]];
		// 색인 텍스트 = 소제목 + 문단 + 문서 제목. 제목을 빼면 Recall@5가 1.00 -> 0.947(S2 실험).
		const TArray<FString> Tokens = Tokenize(Chunk.Heading + TEXT(" ") + Chunk.Text + TEXT(" ") + Meta.Title);

		TMap<FString, int32>& Freq = TermFreqs.AddDefaulted_GetRef();
		for (const FString& Token : Tokens)
		{
			++Freq.FindOrAdd(Token);
		}
		for (const TPair<FString, int32>& Pair : Freq)
		{
			++DocFreq.FindOrAdd(Pair.Key);
		}
		ChunkLengths.Add(Tokens.Num());
		TotalLength += Tokens.Num();
	}
	AvgChunkLength = Chunks.Num() > 0 ? double(TotalLength) / Chunks.Num() : 0.0;
}

double FTunerDesignDocs::Idf(const FString& Term) const
{
	// BM25 IDF(음수가 나오지 않는 형태): ln(1 + (N - df + 0.5) / (df + 0.5))
	const double N = Chunks.Num();
	const int32* Found = DocFreq.Find(Term);
	const double Df = Found ? *Found : 0.0;
	return FMath::Loge(1.0 + (N - Df + 0.5) / (Df + 0.5));
}

TValueOrError<FTunerDocSearchResult, FString> FTunerDesignDocs::Search(const FString& Query, const FString& WeaponIdOrAlias, int32 TopK, double NoMatchMin) const
{
	FTunerDocSearchResult Result;
	Result.NoMatchMin = NoMatchMin;

	// 무기 필터: 제원 표에 있는 무기만. 없으면 오류(되묻기 대상).
	const FString WeaponKey = WeaponIdOrAlias.TrimStartAndEnd();
	if (!WeaponKey.IsEmpty())
	{
		const FTunerWeaponSpec* Spec = FindWeaponSpec(WeaponKey);
		if (!Spec)
		{
			TArray<FString> Known;
			for (const FTunerWeaponSpec& W : WeaponSpecs)
			{
				Known.Add(W.Id);
			}
			return MakeError(FString::Printf(TEXT("제원 표에 없는 무기: %s (있는 무기: %s)"), *WeaponKey, *FString::Join(Known, TEXT(", "))));
		}
		Result.WeaponId = Spec->Id;
	}
	if (Query.TrimStartAndEnd().IsEmpty())
	{
		return MakeError(TEXT("질의가 비어 있음"));
	}
	TopK = FMath::Clamp(TopK, 1, 20);

	// 질의 토큰(가중치 1) + 동의어 확장(가중치 SynonymWeight). 같은 토큰은 한 번만 센다.
	for (const FString& Token : Tokenize(Query))
	{
		Result.QueryTerms.Add(Token, 1.0);
	}
	// 동의어는 부분 일치(예: "벌어지다"에 "벌어"). 공백·'-'를 지운 질의 문자열에서 찾는다.
	const FString NormalizedQuery = NormalizeKey(Query);
	for (const TArray<FString>& Group : SynonymGroups)
	{
		const bool bGroupHit = Group.ContainsByPredicate([&NormalizedQuery](const FString& Word)
		{
			const FString Key = NormalizeKey(Word);
			return !Key.IsEmpty() && NormalizedQuery.Contains(Key);
		});
		if (!bGroupHit)
		{
			continue;
		}
		for (const FString& Word : Group)
		{
			for (const FString& Token : Tokenize(Word))
			{
				if (!Result.QueryTerms.Contains(Token))
				{
					Result.QueryTerms.Add(Token, SynonymWeight);
				}
			}
		}
	}

	// 정규화 분모: 질의가 받을 수 있는 최대 점수(모든 토큰이 tf 무한대로 맞을 때의 상한) = Σ w·idf·(k1+1)
	double MaxScore = 0.0;
	for (const TPair<FString, double>& Term : Result.QueryTerms)
	{
		MaxScore += Term.Value * Idf(Term.Key) * (BM25K1 + 1.0);
	}

	TArray<FTunerDocHit> Hits;
	for (int32 ChunkIndex = 0; ChunkIndex < Chunks.Num(); ++ChunkIndex)
	{
		const FTunerDocMeta& Meta = Docs[ChunkDocIndex[ChunkIndex]];
		if (!Result.WeaponId.IsEmpty() && Meta.Weapon != Result.WeaponId && Meta.Weapon != TEXT("공통"))
		{
			continue;
		}

		const TMap<FString, int32>& Freq = TermFreqs[ChunkIndex];
		const double LengthNorm = 1.0 - BM25B + BM25B * (AvgChunkLength > 0.0 ? ChunkLengths[ChunkIndex] / AvgChunkLength : 1.0);
		double Score = 0.0;
		for (const TPair<FString, double>& Term : Result.QueryTerms)
		{
			if (const int32* Tf = Freq.Find(Term.Key))
			{
				Score += Term.Value * Idf(Term.Key) * (*Tf * (BM25K1 + 1.0)) / (*Tf + BM25K1 * LengthNorm);
			}
		}
		if (Score <= 0.0)
		{
			continue;
		}

		const FTunerDocChunk& Chunk = Chunks[ChunkIndex];
		FTunerDocHit& Hit = Hits.AddDefaulted_GetRef();
		Hit.ChunkId = Chunk.ChunkId;
		Hit.DocId = Chunk.DocId;
		Hit.DocTitle = Meta.Title;
		Hit.Heading = Chunk.Heading;
		Hit.Kind = Meta.Kind;
		Hit.Date = Meta.Date;
		Hit.Status = Meta.Status;
		Hit.Weapon = Meta.Weapon;
		Hit.Text = Chunk.Text;
		Hit.Score = Score;
		Hit.Relevance = MaxScore > 0.0 ? Score / MaxScore : 0.0;
	}

	Hits.Sort([](const FTunerDocHit& A, const FTunerDocHit& B)
	{
		return A.Score != B.Score ? A.Score > B.Score : A.ChunkId < B.ChunkId;
	});

	Result.TopRelevance = Hits.IsEmpty() ? 0.0 : Hits[0].Relevance;
	if (Result.TopRelevance < NoMatchMin)
	{
		Result.bNoMatch = true;
		return MakeValue(MoveTemp(Result));
	}
	if (Hits.Num() > TopK)
	{
		Hits.SetNum(TopK);
	}
	Result.Hits = MoveTemp(Hits);
	return MakeValue(MoveTemp(Result));
}

const FTunerWeaponSpec* FTunerDesignDocs::FindWeaponSpec(const FString& IdOrAlias) const
{
	const FString Key = NormalizeKey(IdOrAlias);
	if (Key.IsEmpty())
	{
		return nullptr;
	}
	for (const FTunerWeaponSpec& Spec : WeaponSpecs)
	{
		if (NormalizeKey(Spec.Id) == Key || (!Spec.LyraWeapon.IsEmpty() && NormalizeKey(Spec.LyraWeapon) == Key))
		{
			return &Spec;
		}
		for (const FString& Alias : Spec.Aliases)
		{
			if (NormalizeKey(Alias) == Key)
			{
				return &Spec;
			}
		}
	}
	return nullptr;
}

bool FTunerDesignDocs::HasSource(const FString& ChunkOrDocId) const
{
	return ChunkIndexById.Contains(ChunkOrDocId) || DocIndexById.Contains(ChunkOrDocId);
}

const FTunerDocChunk* FTunerDesignDocs::FindChunk(const FString& ChunkId) const
{
	const int32* Index = ChunkIndexById.Find(ChunkId);
	return Index ? &Chunks[*Index] : nullptr;
}

const FTunerDocMeta* FTunerDesignDocs::FindDoc(const FString& DocId) const
{
	const int32* Index = DocIndexById.Find(DocId);
	return Index ? &Docs[*Index] : nullptr;
}

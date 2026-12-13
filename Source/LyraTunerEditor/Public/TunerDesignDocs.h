#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

#include "TunerDesignDocs.generated.h"

/**
 * v0.5 기획 문서 검색(RAG의 검색 부분). AI 없이 동작한다.
 * 자료: 플러그인 `DesignDocs/`(docs/*.md, synonyms.json, specs.json). 전부 가상 데이터.
 * - 청크: `## ` 제목 하나와 그 아래 문단. id = `doc-id#n`(n은 1부터).
 * - 토큰: 영숫자 단어 + 한글 어절 + 한글 바이그램(두 글자씩 겹쳐 자른 조각). 조사가 붙어도 바이그램으로 일치한다.
 * - 점수: 메모리 BM25. 동의어로 늘어난 단어는 가중치를 낮춘다.
 * - NoMatch: 정규화 점수(질의가 받을 수 있는 최대 점수 대비 비율)가 기준 미만이면 빈 결과.
 */

/** 문서 한 편의 앞머리와 제목. */
struct LYRATUNEREDITOR_API FTunerDocMeta
{
	FString Id;
	/** `# ` 문서 제목. */
	FString Title;
	/** 앞머리 `종류`(설정서, 밸런스 가이드, 플레이테스트 피드백, 회의록, 패치노트). */
	FString Kind;
	/** 앞머리 `날짜`(YYYY-MM-DD). */
	FString Date;
	/** 앞머리 `무기`(VK-30, HX-12, 공통). */
	FString Weapon;
	/** 앞머리 `상태`(current / superseded). */
	FString Status;
	/** 앞머리 `가상`. */
	bool bFictional = false;
};

/** 검색 단위가 되는 문단 조각. */
struct LYRATUNEREDITOR_API FTunerDocChunk
{
	/** `doc-id#n`. */
	FString ChunkId;
	FString DocId;
	/** `## ` 소제목. */
	FString Heading;
	/** 소제목 아래 문단(빈 줄 제외, 줄은 공백으로 이음). */
	FString Text;
	/** 문서 안 번호(1부터). */
	int32 Index = 0;
};

/** 검색 결과 한 건. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerDocHit
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ChunkId;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DocId;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DocTitle;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Heading;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Kind;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Date;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Status;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Weapon;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Text;
	/** BM25 원점수. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Score = 0.0;
	/** 정규화 점수(0~1). NoMatch 판정에 쓴다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Relevance = 0.0;
};

USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerDocSearchResult
{
	GENERATED_BODY()

	/** 점수 높은 순. NoMatch면 비어 있다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerDocHit> Hits;
	/** 근거 문서 없음(최고 정규화 점수가 기준 미만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bNoMatch = false;
	/** 필터 뒤 최고 정규화 점수(NoMatch여도 기록). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double TopRelevance = 0.0;
	/** 적용한 기준. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double NoMatchMin = 0.0;
	/** 무기 필터로 확정한 제원 표 id(필터 없으면 빈 문자열). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString WeaponId;
	/** 질의 토큰과 가중치(동의어 확장 포함). 디버깅·설명용. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TMap<FString, double> QueryTerms;
};

/** 제원 표의 목표 하나. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSpecTarget
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Id;
	/** SpreadAtShot, MaxSpread, RecoveryTime, ShotsToKill, MagazineSize. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Metric;
	/** 조건(shot_index, shot_count, aiming, standing_still, distance_m, weak_spot). bool은 1/0. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TMap<FString, double> Condition;
	/** LessEqual, GreaterEqual, Equal. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Compare;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Value = 0.0;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Unit;
	/** 출처 문서 id. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Sources;
	/** 현재 값(없으면 미확인). MCP 반환에는 아래 bHasSimCurrent·SimCurrentValue가 쓰인다. */
	TOptional<double> SimCurrent;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bHasSimCurrent = false;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double SimCurrentValue = 0.0;
	/** estimate, simulated, measured, computed, unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString SimBasis;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Note;
};

/** 제원 표의 무기 한 행. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponSpec
{
	GENERATED_BODY()

	/** 코드명(예: VK-30). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Id;
	/** 시뮬레이터·스탯 레지스트리의 무기 이름(예: Rifle). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString LyraWeapon;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Aliases;
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerSpecTarget> Targets;
};

class LYRATUNEREDITOR_API FTunerDesignDocs
{
public:
	/** NoMatch 기준(정규화 점수). `Eval/retrieval.json`의 nomatch_score_min과 같아야 한다(테스트로 확인). */
	static constexpr double DefaultNoMatchMin = 0.085;
	/** 동의어로 늘어난 토큰의 가중치. 1.0이면 MRR이 떨어지고 NoMatch 간격이 사라졌다(S2 실험). */
	static constexpr double SynonymWeight = 0.5;
	static constexpr double BM25K1 = 1.2;
	static constexpr double BM25B = 0.75;

	/** 플러그인 `DesignDocs/` 경로. 플러그인을 못 찾으면 빈 문자열. */
	static FString GetDefaultDir();
	/** `Eval/retrieval.json` 경로. */
	static FString GetDefaultRetrievalPath();

	/** 기본 경로에서 읽는다. */
	static TValueOrError<FTunerDesignDocs, FString> LoadDefault();
	/** `Dir/docs/*.md`, `Dir/synonyms.json`, `Dir/specs.json`을 읽어 색인을 만든다. */
	static TValueOrError<FTunerDesignDocs, FString> LoadFromDir(const FString& Dir);

	/** md 한 편을 앞머리와 청크로 나눈다. 앞머리(`---` 사이)와 필수 키(id, 종류, 날짜, 무기, 상태)가 없으면 오류. */
	static TValueOrError<void, FString> ParseDocument(const FString& Markdown, FTunerDocMeta& OutMeta, TArray<FTunerDocChunk>& OutChunks);

	/** 색인·질의 공용 토큰화. 소문자, 영숫자 사이 '-' 제거(VK-30 -> vk30), 소수점 숫자 유지(2.5). 한글은 어절 + 바이그램. */
	static TArray<FString> Tokenize(const FString& Text);
	/** 비교용: 엔진 단어 분리기(FBreakIterator::CreateWordBreakIterator)로 자른 단어(소문자, 문장부호·공백 제외). */
	static TArray<FString> TokenizeWithBreakIterator(const FString& Text);
	/** 이름 비교용 정규화: 소문자, 공백·'-' 제거. */
	static FString NormalizeKey(const FString& Text);

	/**
	 * 검색. WeaponIdOrAlias가 비어 있으면 필터 없음, 아니면 그 무기 문서와 "공통" 문서만.
	 * 제원 표에 없는 무기면 오류(에이전트가 되묻게 한다). TopK는 1~20으로 자른다.
	 */
	TValueOrError<FTunerDocSearchResult, FString> Search(const FString& Query, const FString& WeaponIdOrAlias, int32 TopK, double NoMatchMin = DefaultNoMatchMin) const;

	/** 코드명·별칭·Lyra 무기 이름으로 제원 행을 찾는다(대소문자·'-'·공백 무시). */
	const FTunerWeaponSpec* FindWeaponSpec(const FString& IdOrAlias) const;
	/** 출처 id(청크 id 또는 문서 id)가 있는지. */
	bool HasSource(const FString& ChunkOrDocId) const;
	const FTunerDocChunk* FindChunk(const FString& ChunkId) const;
	const FTunerDocMeta* FindDoc(const FString& DocId) const;

	const TArray<FTunerDocMeta>& GetDocs() const { return Docs; }
	const TArray<FTunerDocChunk>& GetChunks() const { return Chunks; }
	const TArray<FTunerWeaponSpec>& GetWeaponSpecs() const { return WeaponSpecs; }

private:
	void BuildIndex();
	double Idf(const FString& Term) const;

	TArray<FTunerDocMeta> Docs;
	TArray<FTunerDocChunk> Chunks;
	TMap<FString, int32> DocIndexById;
	TMap<FString, int32> ChunkIndexById;
	/** 청크별 문서 번호(Docs 인덱스). */
	TArray<int32> ChunkDocIndex;

	/** 동의어 그룹(canonical + terms). */
	TArray<TArray<FString>> SynonymGroups;
	TArray<FTunerWeaponSpec> WeaponSpecs;

	/** BM25 색인: 청크별 토큰 빈도와 길이, 토큰별 문서 빈도. */
	TArray<TMap<FString, int32>> TermFreqs;
	TArray<int32> ChunkLengths;
	TMap<FString, int32> DocFreq;
	double AvgChunkLength = 0.0;
};

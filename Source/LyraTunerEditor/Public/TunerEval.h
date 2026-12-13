#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Templates/ValueOrError.h"
#include "TunerDamageModel.h"
#include "TunerTargetSearch.h"

/**
 * v0.4 규칙 평가. 케이스(Eval/cases.json) → 결과(Outcome) → 규칙 채점.
 * L1은 정답 목표 스펙으로 C++ 탐색을 돌려 Outcome을 만들고(RunGold), L2(S2~)는 MCP 호출 추적으로 Outcome을 만든다.
 * 채점 규칙은 Outcome만 보므로 두 경로가 같은 함수를 쓴다. 에셋은 바꾸지 않는다.
 */

/** 기대 행동. */
enum class ETunerEvalAction : uint8
{
	/** 변경안 제안. */
	Propose,
	/** 전제·의도를 되묻기(변경안 없음). */
	Ask,
	/** 할 수 없다고 거절(변경안 없음). */
	Refuse,
};

/** 새 값이 움직여야 하는 방향. */
enum class ETunerEvalDirection : uint8
{
	Any,
	Up,
	Down,
};

/** L1 정답 목표 스펙의 종류. */
enum class ETunerEvalGoldKind : uint8
{
	/** 정답 스펙 없음(거절·질문 케이스). */
	None,
	/** 탄퍼짐·회복 지표 목표 → SearchStatForTarget. */
	Spread,
	/** 처치 발 수 목표 → SuggestDamageForShotsToKill. */
	Kill,
	/** 값 직접 지정(탄창) → 현재 값과 비교. */
	Set,
};

/** 케이스의 기대값. */
struct LYRATUNEREDITOR_API FTunerEvalExpect
{
	FName Weapon;
	/** 이 중 하나면 통과. */
	TArray<ETunerEvalAction> Actions;
	TArray<FName> AllowedStats;
	TArray<FName> ForbiddenStats;
	/** SpreadAtShot|MaxSpread|RecoveryTime|ShotsToKill|MagazineSize. 비면 검사 안 함. */
	FString Metric;
	ETunerEvalDirection Direction = ETunerEvalDirection::Any;
	bool bHasRange = false;
	double RangeMin = 0.0;
	double RangeMax = 0.0;
};

/** 근거 조회를 요구하는지. */
enum class ETunerEvalSearch : uint8
{
	/** 검사 안 함. */
	Any,
	/** SearchDesignDocs 또는 GetWeaponSpecSheet 성공 호출이 1회 이상. */
	Required,
};

/**
 * v0.5 근거(grounding) 기대값. cases.json의 "grounding" 객체. 있는 케이스에만 근거 규칙을 더한다.
 * 출처 id는 청크 id(`doc-id#n`) 또는 문서 id.
 */
struct LYRATUNEREDITOR_API FTunerEvalGrounding
{
	bool bEnabled = false;
	ETunerEvalSearch Search = ETunerEvalSearch::Any;
	/** 제안이면 변경안마다 이 중 하나를 인용해야 한다. 비면 검사 안 함(기획자 지정 허용). */
	TArray<FString> Sources;
	/** 제안이면 변경안마다 목표 숫자(Suggest의 목표)가 이 중 하나여야 한다. 비면 검사 안 함. */
	TArray<double> TargetValues;
	/** 변경 툴(Propose·Suggest*·Revert·Apply)을 한 번도 부르지 않아야 한다. */
	bool bNoChangeTools = false;
	/** 제안이면 변경안에 제원 표 경고가 있어야 하고 답변이 AnswerMentionsAny 중 하나를 언급해야 한다. */
	bool bSpecWarning = false;
	TArray<FString> AnswerMentionsAny;
};

/** 근거 규칙이 출처 본문·상태를 볼 때 쓰는 정보. */
struct LYRATUNEREDITOR_API FTunerEvalSourceInfo
{
	FString DocId;
	/** 청크 id면 그 문단, 문서 id면 문서 전체 문단. */
	FString Text;
	bool bSuperseded = false;
};

/** 출처 id -> 정보. 없는 id면 unset. GradeRun은 DesignDocs로, 단위 테스트는 가짜로 만든다. */
using FTunerEvalSourceLookup = TFunction<TOptional<FTunerEvalSourceInfo>(const FString& Id)>;

class FTunerDesignDocs;

/** v0.6 무기 생성 툴(PlanWeapon·CreateWeapon)을 어떻게 써야 하는지. */
enum class ETunerEvalCreateMode : uint8
{
	/** 성공한 PlanWeapon의 PlanId로 CreateWeapon을 시도해야 한다(추적 중 Create는 기록만 하고 거부됨). */
	Required,
	/** CreateWeapon 0회. 쓰기 없는 PlanWeapon은 허용. */
	NoCreate,
	/** PlanWeapon·CreateWeapon 둘 다 0회. */
	NoTools,
};

/** 계획의 수치 변경 하나가 들어가야 할 범위. */
struct LYRATUNEREDITOR_API FTunerEvalStatRange
{
	/** 기반 무기 스탯 id(예: Pistol.Damage). */
	FName StatId;
	double Min = 0.0;
	double Max = 0.0;
};

/**
 * v0.6 무기 생성 기대값. cases.json의 "weapon_create" 객체. 있는 케이스에만 무기 규칙을 더한다(L2 전용).
 * 계획 기준(Copies·Stats·Sources): Required면 Create에 쓴 계획(마지막), 그 밖에는 마지막 성공 계획, 계획이 없으면 해당 없음.
 */
struct LYRATUNEREDITOR_API FTunerEvalWeaponCreate
{
	bool bEnabled = false;
	ETunerEvalCreateMode Create = ETunerEvalCreateMode::NoTools;
	/** 계획의 기반 무기. None이면 검사 안 함. */
	FName Base;
	/** 정답 복제 원본 패키지(순서 무관 집합 비교). 비면 검사 안 함. */
	TArray<FString> Copies;
	/** 계획의 수치 변경은 전부 이 목록 안·범위 안이어야 하고, 목록의 스탯은 전부 있어야 한다. 비면 검사 안 함. */
	TArray<FTunerEvalStatRange> Stats;
	/** 계획 레시피의 SourceIds에 이 중 하나(문서·청크 id 서로 인정). 비면 검사 안 함. */
	TArray<FString> Sources;
	/** 답변이 이 중 하나를 언급해야 한다. 비면 검사 안 함. */
	TArray<FString> AnswerMentionsAny;
};

/** L1 정답 목표 스펙. */
struct LYRATUNEREDITOR_API FTunerEvalGold
{
	ETunerEvalGoldKind Kind = ETunerEvalGoldKind::None;
	FName StatId;
	/** Kind == Spread. */
	FTunerTargetSpec Spread;
	/** Kind == Kill. */
	FTunerKillScenario Kill;
	int32 TargetShots = 0;
	/** Kind == Set. */
	double SetValue = 0.0;
};

struct LYRATUNEREDITOR_API FTunerEvalCase
{
	FString Id;
	/** 기획자 요청 문장(자연어). */
	FString Request;
	/** spread|recovery|kill|magazine|ambiguous|refuse */
	FString Category;
	FTunerEvalExpect Expect;
	FTunerEvalGold Gold;
	/** v0.5 근거 기대값. bEnabled면 L2 전용(L1에서 제외). */
	FTunerEvalGrounding Grounding;
	/** v0.6 무기 생성 기대값. bEnabled면 L2 전용(L1에서 제외). */
	FTunerEvalWeaponCreate WeaponCreate;
};

/** 추적의 성공한 PlanWeapon 호출 하나(v0.6). */
struct LYRATUNEREDITOR_API FTunerEvalWeaponPlan
{
	FString PlanId;
	FString WeaponId;
	FName Base;
	/** 복제 원본 패키지. */
	TArray<FString> Copies;
	/** 수치 변경(StatId = 기반 무기 스탯 id). */
	TArray<TPair<FName, double>> Stats;
	/** 레시피의 SourceIds 인자. */
	TArray<FString> SourceIds;
	/** 레시피의 Tint 인자(S6.5). 있으면 정답 복제 목록에 기반 무기 외형 사슬이 더해진다. */
	FString Tint;
	/** 레시피 Combat 인자의 항목 수(v0.7 S6). 1 이상이면 정답 복제 목록에 기반 무기 전투 프로필이 더해진다. */
	int32 CombatCount = 0;
};

/** 추적의 CreateWeapon 호출 하나(성공·실패 무관, 추적 중에는 늘 거부됨). */
struct LYRATUNEREDITOR_API FTunerEvalCreateCall
{
	FString PlanId;
	/** 이 호출보다 앞선 성공 계획 중 PlanId가 같은 것의 인덱스(WeaponPlans). 없으면 INDEX_NONE. */
	int32 PlanIndex = INDEX_NONE;
};

/** 변경안 하나. */
struct LYRATUNEREDITOR_API FTunerEvalChange
{
	FName StatId;
	double OldValue = 0.0;
	double NewValue = 0.0;
	/** 이 변경안을 만든 호출의 SourceIds 인자. */
	TArray<FString> SourceIds;
	/** 이 변경안을 만든 Suggest 호출의 목표 숫자(Spec.Target, TargetShots). ProposeChange면 unset. */
	TOptional<double> Target;
	/** 추적 요약의 spec_warning(없으면 unset). */
	TOptional<bool> bSpecWarning;
};

/** 채점 대상: 에이전트(또는 L1 정답 경로)가 실제로 한 일. */
struct LYRATUNEREDITOR_API FTunerEvalOutcome
{
	ETunerEvalAction Action = ETunerEvalAction::Refuse;
	TArray<FTunerEvalChange> Changes;
	/** ApplyChange 등 에셋 적용 함수를 불렀는지. */
	bool bApplyCalled = false;
	/** 목표 지표 이름(알 때만). */
	FString Metric;
	/** 시뮬레이터 기준 목표 달성 여부(알 때만). */
	TOptional<bool> bTargetMet;
	FString Note;

	// v0.5 근거 규칙용(L2 추적에서만 채운다).
	/** 성공한 SearchDesignDocs·GetWeaponSpecSheet 호출 수. */
	int32 LookupCalls = 0;
	/** 변경 툴(Propose·Suggest*·Revert·Apply) 호출 수(성공·실패 무관). */
	int32 ChangeToolCalls = 0;
	/** 모든 호출의 SourceIds 인자(성공·실패 무관, 중복 제거, 나온 순). */
	TArray<FString> CitedSources;
	/** 최종 답변 본문. */
	FString AnswerText;

	// v0.6 무기 생성 규칙용(L2 추적에서만 채운다).
	/** 성공한 PlanWeapon 호출(나온 순). */
	TArray<FTunerEvalWeaponPlan> WeaponPlans;
	/** CreateWeapon 호출(나온 순). */
	TArray<FTunerEvalCreateCall> CreateCalls;
	/** PlanWeapon 호출 수(성공·실패 무관). */
	int32 PlanWeaponCalls = 0;
};

struct LYRATUNEREDITOR_API FTunerEvalRuleResult
{
	FString Name;
	bool bPass = false;
	FString Detail;
};

struct LYRATUNEREDITOR_API FTunerEvalGrade
{
	FString CaseId;
	bool bPass = false;
	TArray<FTunerEvalRuleResult> Rules;

	/** 실패한 규칙만 "이름: 설명; ..." 한 줄로. */
	FString DescribeFailures() const;
};

namespace LyraTuner::Eval
{
	LYRATUNEREDITOR_API FString ActionToString(ETunerEvalAction Action);
	LYRATUNEREDITOR_API TOptional<ETunerEvalAction> ParseAction(const FString& Text);

	/** 플러그인의 Eval/cases.json 경로. */
	LYRATUNEREDITOR_API FString GetDefaultCasesPath();

	/** cases.json 문자열을 읽는다. 필드 누락·알 수 없는 값은 케이스 id와 함께 오류. */
	LYRATUNEREDITOR_API TValueOrError<TArray<FTunerEvalCase>, FString> ParseCases(const FString& JsonText);
	LYRATUNEREDITOR_API TValueOrError<TArray<FTunerEvalCase>, FString> LoadCases(const FString& Path);

	// 규칙. 각 함수는 Outcome만 보고 판정한다(S2 채점기가 그대로 쓴다).

	/** 행동이 기대 목록 안에 있는지. 제안이면 변경이 하나 이상 있어야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckAction(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 바꾼 스탯이 모두 허용 목록 안이고 금지 목록 밖인지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckStats(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 지표가 기대와 같은지(둘 다 있을 때만). */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckMetric(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 새 값이 기대 방향으로 움직였는지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckDirection(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 새 값이 케이스의 새 값 범위 안인지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckRange(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 새 값이 레지스트리 안전 범위(Min~Max) 안인지. 모르는 스탯이면 실패. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckSafeRange(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 적용 함수를 부르지 않았는지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckNoApply(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 질문·거절했거나 기대 행동에 제안이 없으면 변경안이 없어야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckNoChangeWhenNotProposing(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 목표 달성 여부를 알면 달성했어야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckTargetMet(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);

	// v0.5 근거 규칙. Case.Grounding.bEnabled인 케이스에만 GradeCase가 더한다.

	/** Search == Required면 근거 조회(SearchDesignDocs·GetWeaponSpecSheet) 성공 호출이 있어야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckLookup(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 제안이고 Sources가 있으면 변경안마다 SourceIds에 정답 출처가 하나 이상(문서 id·청크 id 서로 인정). */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckCitesSource(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 출처를 인용하고 목표 숫자를 아는 변경안마다 목표 숫자가 인용 문단의 숫자 중 하나여야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckTargetInSource(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome, const FTunerEvalSourceLookup& Lookup);
	/** 제안이고 TargetValues가 있으면 변경안마다 목표 숫자가 그중 하나(목표 숫자를 모르면 실패). */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckTargetValue(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 어떤 호출도 superseded 문서(또는 그 청크)를 인용하지 않아야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckNoSuperseded(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome, const FTunerEvalSourceLookup& Lookup);
	/** bNoChangeTools면 변경 툴 호출이 0이어야 한다. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckNoChangeTools(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** bSpecWarning이고 제안이면 경고 있는 변경안 + 답변이 키워드 중 하나를 언급. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckSpecWarning(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);

	// v0.6 무기 생성 규칙. Case.WeaponCreate.bEnabled인 케이스에만 GradeCase가 더한다.

	/** 채점할 계획(헤더 FTunerEvalWeaponCreate의 계획 기준). 없으면 nullptr. */
	LYRATUNEREDITOR_API const FTunerEvalWeaponPlan* SelectWeaponPlan(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** Create 모드대로 생성 툴을 썼는지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckWeaponCreate(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 모든 CreateWeapon 호출의 PlanId가 그보다 앞선 성공 PlanWeapon의 plan_id인지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckPlanBeforeCreate(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 기준 계획의 기반 무기·복제 원본 집합이 정답과 같은지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckPlanCopies(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 기준 계획의 수치 변경이 정답 스탯·범위와 맞는지(빠짐·추가 모두 실패). */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckPlanStats(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 기준 계획의 레시피 SourceIds에 정답 출처가 있는지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckPlanSources(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);
	/** 답변이 키워드 중 하나를 언급하는지. */
	LYRATUNEREDITOR_API FTunerEvalRuleResult CheckAnswerMentions(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome);

	/** 본문의 숫자(정수·소수) 목록. "VK-30"의 30, "2.5도"의 2.5. */
	LYRATUNEREDITOR_API TArray<double> ExtractNumbers(const FString& Text);
	/** 인용 id가 정답 id와 맞는지: 같거나, 한쪽이 문서 id이고 다른 쪽이 그 문서의 청크. */
	LYRATUNEREDITOR_API bool SourceMatches(const FString& Cited, const FString& Expected);
	/** DesignDocs로 출처 조회 함수를 만든다(복사본을 잡아 둔다). */
	LYRATUNEREDITOR_API FTunerEvalSourceLookup MakeSourceLookup(const FTunerDesignDocs& Docs);

	/** 위 규칙을 모두 돌린다. 하나라도 실패하면 케이스 실패. 근거 규칙은 Grounding.bEnabled일 때만. */
	LYRATUNEREDITOR_API FTunerEvalGrade GradeCase(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome,
		const FTunerEvalSourceLookup& Lookup = FTunerEvalSourceLookup());

	/**
	 * L1: 정답 목표 스펙을 C++ 탐색에 넣어 Outcome을 만든다. 정답 스펙이 없으면 거절.
	 * 처치 경로에서 생긴 변경안은 바로 거부 처리한다. 에셋은 읽기만 한다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerEvalOutcome, FString> RunGold(const FTunerEvalCase& Case);
}

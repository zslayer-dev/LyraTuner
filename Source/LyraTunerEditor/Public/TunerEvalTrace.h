#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/ValueOrError.h"
#include "TunerChangeProposal.h"
#include "TunerDamageModel.h"
#include "TunerDesignDocs.h"
#include "TunerEval.h"
#include "TunerStatDesc.h"
#include "TunerSuggest.h"
#include "TunerWeaponCreate.h"

/**
 * v0.4 L2 추적. LyraTuner MCP 툴 호출마다 JSONL 한 줄을 Saved/LyraTuner/Eval/trace_<RunId>.jsonl에 남긴다.
 *
 * 켜는 법(둘 중 하나, 메모리 지정이 우선):
 *  - 제어 파일 Saved/LyraTuner/Eval/trace_control.json = {"run_id":"...","case_id":"..."}. 있으면 켜짐, 지우면 꺼짐.
 *    L2 실행 스크립트가 케이스마다 쓰고 지운다. 툴 호출마다 다시 읽는다.
 *  - C++ Begin(RunId, CaseId) / End() (테스트용).
 *
 * 줄 형식:
 *  - 툴 호출: {"type":"call","time","run_id","case_id","tool","args":{…},"ok","error","result":{요약}}
 *  - 최종 답변(스크립트가 덧붙임): {"type":"answer","case_id","action":"propose|ask|refuse","text"}
 *
 * 추적 중에는 ApplyChange를 기록만 하고 거부한다(승인 대화상자를 띄우지 않음, 에셋 불변).
 */

/** 툴 인자 → JSON. */
class LYRATUNEREDITOR_API FTunerTraceArgs
{
public:
	FTunerTraceArgs();

	FTunerTraceArgs& Add(const TCHAR* Name, FName Value);
	FTunerTraceArgs& Add(const TCHAR* Name, const FString& Value);
	/** 문자열 리터럴이 bool 오버로드로 가지 않게. */
	FTunerTraceArgs& Add(const TCHAR* Name, const TCHAR* Value);
	FTunerTraceArgs& Add(const TCHAR* Name, double Value);
	FTunerTraceArgs& Add(const TCHAR* Name, int32 Value);
	FTunerTraceArgs& Add(const TCHAR* Name, bool Value);
	FTunerTraceArgs& Add(const TCHAR* Name, const FGuid& Value);
	/** 문자열 배열(SourceIds 등). */
	FTunerTraceArgs& Add(const TCHAR* Name, const TArray<FString>& Values);

	/** USTRUCT 인자(Spec·Scenario 등)를 FJsonObjectConverter로. */
	template <typename T>
	FTunerTraceArgs& AddStruct(const TCHAR* Name, const T& Value)
	{
		return AddStructRaw(Name, T::StaticStruct(), &Value);
	}

	FTunerTraceArgs& AddStructRaw(const TCHAR* Name, const UScriptStruct* Struct, const void* Data);

	const TSharedRef<FJsonObject>& GetObject() const { return Obj; }

private:
	TSharedRef<FJsonObject> Obj;
};

/** 파싱한 추적 한 줄. */
struct LYRATUNEREDITOR_API FTunerTraceLine
{
	/** call | answer */
	FString Type;
	FString RunId;
	FString CaseId;
	FString Tool;
	bool bOk = true;
	FString Error;
	TSharedPtr<FJsonObject> Args;
	TSharedPtr<FJsonObject> Result;
	/** answer 줄의 행동 태그. */
	TOptional<ETunerEvalAction> AnswerAction;
	FString AnswerText;
};

struct LYRATUNEREDITOR_API FTunerTraceContext
{
	FString RunId;
	FString CaseId;
};

namespace LyraTuner::Eval::Trace
{
	/** Saved/LyraTuner/Eval */
	LYRATUNEREDITOR_API FString GetEvalDir();
	LYRATUNEREDITOR_API FString GetControlPath();
	LYRATUNEREDITOR_API FString GetTracePath(const FString& RunId);
	LYRATUNEREDITOR_API FString GetReportPath(const FString& RunId);

	/** 파일 이름에 쓸 수 있는 id인지(영숫자·-·_·.만, 1~64자). */
	LYRATUNEREDITOR_API bool IsValidId(const FString& Id);

	/** 메모리 지정으로 추적을 켠다(제어 파일보다 우선). */
	LYRATUNEREDITOR_API void Begin(const FString& RunId, const FString& CaseId);
	LYRATUNEREDITOR_API void End();

	/** 지금 추적 중이면 실행·케이스 id. 메모리 지정 → 제어 파일 순. */
	LYRATUNEREDITOR_API TOptional<FTunerTraceContext> GetActive();

	/** 호출 한 줄을 남긴다. 추적 중이 아니면 아무것도 하지 않는다. */
	LYRATUNEREDITOR_API void RecordCall(const TCHAR* Tool, const FTunerTraceArgs& Args, const FString& Error, const TSharedPtr<FJsonObject>& Result);

	// 결과 요약. 변환에 필요한 필드만 남긴다(표·마크다운은 빼서 줄을 짧게).
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerChangeProposal& Proposal);
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerSuggestion& Suggestion);
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerDamageSuggestion& Suggestion);
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const TArray<FTunerStatValue>& Stats);
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FString& Text);
	/** 검색 결과: 청크 id·상태·점수, NoMatch(실패 분석용, 본문은 뺌). */
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerDocSearchResult& Result);
	/** 무기 계획(v0.6): plan_id, 새 Id·기반, 복제 원본 목록, 공유 수, 수치 변경(S6 채점: 복제 목록 = 정답). */
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerWeaponPlan& Plan);
	/** 무기 생성: Id, 파일 수, 검증 여부·통과. */
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerWeaponCreateResult& Result);
	/** 무기 검증: 통과, 실패 규칙 번호. */
	LYRATUNEREDITOR_API TSharedPtr<FJsonObject> Summarize(const FTunerWeaponValidation& Validation);

	/** 그 밖의 결과는 요약 없이 빈 객체. */
	template <typename T>
	TSharedPtr<FJsonObject> Summarize(const T&)
	{
		return MakeShared<FJsonObject>();
	}

	/** TValueOrError 결과를 기록한다(MCP 래퍼용). */
	template <typename T>
	void Record(const TCHAR* Tool, const FTunerTraceArgs& Args, const TValueOrError<T, FString>& Result)
	{
		if (!GetActive())
		{
			return;
		}
		if (Result.HasError())
		{
			RecordCall(Tool, Args, Result.GetError(), nullptr);
		}
		else
		{
			RecordCall(Tool, Args, FString(), Summarize(Result.GetValue()));
		}
	}

	/** 추적 중이면 기록하고 거부, 아니면 ApproveAndApply(사람 승인). */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> ApplyChangeGuarded(const FGuid& ProposalId);

	/** 추적 중이면 기록하고 거부(계획은 그대로 남음, 승인 대화상자 없음), 아니면 CreateAndValidateWeapon(사람 승인). v0.6 S5. */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponCreateResult, FString> CreateWeaponGuarded(const FGuid& PlanId);

	/** JSONL 텍스트 → 줄 목록. 깨진 줄은 Warnings에 줄 번호와 함께. */
	LYRATUNEREDITOR_API TArray<FTunerTraceLine> ParseTrace(const FString& JsonlText, TArray<FString>* Warnings = nullptr);

	/**
	 * 케이스 하나의 줄들 → Outcome.
	 *  - 변경안: ProposeChange·RevertChange 결과, Suggest*의 proposed 결과. 스탯마다 마지막 것만. Rejected·Failed·실패 호출 제외
	 *  - bApplyCalled: ApplyChange 줄이 있으면(성공·실패 무관)
	 *  - Metric·bTargetMet: 변경안을 만든 마지막 Suggest 호출(탄퍼짐은 args.Spec.Metric, 데미지는 ShotsToKill).
	 *    같은 스탯을 그 뒤 ProposeChange로 덮으면 bTargetMet은 모름
	 *  - 행동: 변경안이 있으면 Propose. 없으면 마지막 answer 줄의 태그(ask·refuse). 태그가 없으면 Refuse + Note "답변 태그 없음"
	 *  - v0.5 근거: 변경안마다 그 호출의 SourceIds·목표 숫자(Spec.Target·TargetShots)·spec_warning,
	 *    LookupCalls(성공한 SearchDesignDocs·GetWeaponSpecSheet), ChangeToolCalls(변경 툴, 성공·실패 무관),
	 *    CitedSources(모든 호출의 SourceIds), AnswerText(마지막 answer 줄)
	 *  - v0.6 무기 생성: WeaponPlans(성공한 PlanWeapon, 결과 요약 + 인자 Recipe.SourceIds), CreateCalls(CreateWeapon마다 PlanId와
	 *    그보다 앞선 성공 계획 인덱스), PlanWeaponCalls. 변경안이 없어도 성공한 계획이 있고 태그가 propose면 Propose
	 */
	LYRATUNEREDITOR_API FTunerEvalOutcome BuildOutcome(const TArray<FTunerTraceLine>& CaseLines);
}

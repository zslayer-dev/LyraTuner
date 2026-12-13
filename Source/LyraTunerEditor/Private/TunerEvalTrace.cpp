#include "TunerEvalTrace.h"

#include "HAL/FileManager.h"
#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TunerApproval.h"

namespace
{
	/** Begin()으로 지정한 추적(제어 파일보다 우선). */
	TOptional<FTunerTraceContext> GMemoryContext;

	TSharedRef<FJsonObject> ProposalToJson(const FTunerChangeProposal& P)
	{
		TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("id"), P.Id.ToString(EGuidFormats::DigitsWithHyphens));
		J->SetStringField(TEXT("stat"), P.StatId.ToString());
		J->SetNumberField(TEXT("old"), P.OldValue);
		J->SetNumberField(TEXT("new"), P.NewValue);
		J->SetStringField(TEXT("state"), StaticEnum<ETunerProposalState>()->GetNameStringByValue(static_cast<int64>(P.State)));
		J->SetBoolField(TEXT("spec_warning"), P.bSpecWarning);
		if (P.RevertOf.IsValid())
		{
			J->SetStringField(TEXT("revert_of"), P.RevertOf.ToString(EGuidFormats::DigitsWithHyphens));
		}
		return J;
	}

	FString ToCondensedJson(const TSharedRef<FJsonObject>& Obj)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Obj, Writer);
		return Out;
	}

	const TSharedPtr<FJsonObject>* GetObjectFieldPtr(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Name)
	{
		const TSharedPtr<FJsonObject>* Out = nullptr;
		return Obj.IsValid() && Obj->TryGetObjectField(Name, Out) ? Out : nullptr;
	}

	/** result.proposal → 변경. 상태가 Proposed·Applied·Saved가 아니면 없음. */
	TOptional<FTunerEvalChange> ReadProposal(const TSharedPtr<FJsonObject>& Result)
	{
		const TSharedPtr<FJsonObject>* P = GetObjectFieldPtr(Result, TEXT("proposal"));
		if (!P)
		{
			return {};
		}
		FString State;
		(*P)->TryGetStringField(TEXT("state"), State);
		if (State == TEXT("Rejected") || State == TEXT("Failed"))
		{
			return {};
		}
		FString Stat;
		double Old = 0.0, New = 0.0;
		if (!(*P)->TryGetStringField(TEXT("stat"), Stat) || !(*P)->TryGetNumberField(TEXT("old"), Old) || !(*P)->TryGetNumberField(TEXT("new"), New))
		{
			return {};
		}
		FTunerEvalChange Change{ FName(*Stat), Old, New };
		bool bWarning = false;
		if ((*P)->TryGetBoolField(TEXT("spec_warning"), bWarning))
		{
			Change.bSpecWarning = bWarning;
		}
		return Change;
	}

	/** 호출 인자의 SourceIds 배열(없으면 빈 배열). */
	TArray<FString> ReadSourceIds(const TSharedPtr<FJsonObject>& Args)
	{
		TArray<FString> Ids;
		if (Args.IsValid())
		{
			Args->TryGetStringArrayField(TEXT("SourceIds"), Ids);
		}
		return Ids;
	}

	/** 성공한 PlanWeapon 줄 → 계획(결과 요약 + 인자 Recipe.SourceIds). 결과가 없거나 plan_id가 없으면 unset. v0.6 S6. */
	TOptional<FTunerEvalWeaponPlan> ReadWeaponPlan(const FTunerTraceLine& L)
	{
		if (!L.Result.IsValid())
		{
			return {};
		}
		FTunerEvalWeaponPlan Plan;
		if (!L.Result->TryGetStringField(TEXT("plan_id"), Plan.PlanId) || Plan.PlanId.IsEmpty())
		{
			return {};
		}
		L.Result->TryGetStringField(TEXT("weapon_id"), Plan.WeaponId);
		FString Base;
		L.Result->TryGetStringField(TEXT("base"), Base);
		Plan.Base = FName(*Base);
		L.Result->TryGetStringArrayField(TEXT("copies"), Plan.Copies);
		const TArray<TSharedPtr<FJsonValue>>* Stats = nullptr;
		if (L.Result->TryGetArrayField(TEXT("stats"), Stats))
		{
			for (const TSharedPtr<FJsonValue>& V : *Stats)
			{
				const TSharedPtr<FJsonObject>* O = nullptr;
				FString Stat;
				double New = 0.0;
				if (V->TryGetObject(O) && (*O)->TryGetStringField(TEXT("stat"), Stat) && (*O)->TryGetNumberField(TEXT("new"), New))
				{
					Plan.Stats.Emplace(FName(*Stat), New);
				}
			}
		}
		// 인자 Recipe는 FJsonObjectConverter가 필드 이름 첫 글자를 소문자로 바꾼다(sourceIds). FJsonObject 키 조회는 대소문자 무시.
		if (const TSharedPtr<FJsonObject>* Recipe = GetObjectFieldPtr(L.Args, TEXT("Recipe")))
		{
			(*Recipe)->TryGetStringArrayField(TEXT("SourceIds"), Plan.SourceIds);
			(*Recipe)->TryGetStringField(TEXT("Tint"), Plan.Tint);
			const TArray<TSharedPtr<FJsonValue>>* Combat = nullptr;
			if ((*Recipe)->TryGetArrayField(TEXT("Combat"), Combat))
			{
				Plan.CombatCount = Combat->Num();
			}
		}
		return Plan;
	}
}

FTunerTraceArgs::FTunerTraceArgs()
	: Obj(MakeShared<FJsonObject>())
{
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, FName Value)
{
	Obj->SetStringField(Name, Value.ToString());
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, const FString& Value)
{
	Obj->SetStringField(Name, Value);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, const TCHAR* Value)
{
	Obj->SetStringField(Name, Value);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, double Value)
{
	Obj->SetNumberField(Name, Value);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, int32 Value)
{
	Obj->SetNumberField(Name, Value);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, bool Value)
{
	Obj->SetBoolField(Name, Value);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, const TArray<FString>& Values)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const FString& Value : Values)
	{
		// Dom/JsonValue.h:196 FJsonValueString
		Array.Add(MakeShared<FJsonValueString>(Value));
	}
	Obj->SetArrayField(Name, Array);
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::Add(const TCHAR* Name, const FGuid& Value)
{
	Obj->SetStringField(Name, Value.ToString(EGuidFormats::DigitsWithHyphens));
	return *this;
}

FTunerTraceArgs& FTunerTraceArgs::AddStructRaw(const TCHAR* Name, const UScriptStruct* Struct, const void* Data)
{
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	FJsonObjectConverter::UStructToJsonObject(Struct, Data, J);
	Obj->SetObjectField(Name, J);
	return *this;
}

namespace LyraTuner::Eval::Trace
{
	FString GetEvalDir()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LyraTuner"), TEXT("Eval"));
	}

	FString GetControlPath()
	{
		return FPaths::Combine(GetEvalDir(), TEXT("trace_control.json"));
	}

	FString GetTracePath(const FString& RunId)
	{
		return FPaths::Combine(GetEvalDir(), FString::Printf(TEXT("trace_%s.jsonl"), *RunId));
	}

	FString GetReportPath(const FString& RunId)
	{
		return FPaths::Combine(GetEvalDir(), FString::Printf(TEXT("report_%s.md"), *RunId));
	}

	bool IsValidId(const FString& Id)
	{
		if (Id.IsEmpty() || Id.Len() > 64)
		{
			return false;
		}
		for (const TCHAR C : Id)
		{
			if (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('_') && C != TEXT('.'))
			{
				return false;
			}
		}
		return true;
	}

	void Begin(const FString& RunId, const FString& CaseId)
	{
		GMemoryContext = FTunerTraceContext{ RunId, CaseId };
	}

	void End()
	{
		GMemoryContext.Reset();
	}

	TOptional<FTunerTraceContext> GetActive()
	{
		if (GMemoryContext)
		{
			return IsValidId(GMemoryContext->RunId) ? GMemoryContext : TOptional<FTunerTraceContext>();
		}

		const FString ControlPath = GetControlPath();
		if (!IFileManager::Get().FileExists(*ControlPath))
		{
			return {};
		}
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *ControlPath)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			UE_LOG(LogTemp, Warning, TEXT("LyraTuner 추적: 제어 파일을 읽지 못함 %s"), *ControlPath);
			return {};
		}
		FTunerTraceContext Ctx;
		Root->TryGetStringField(TEXT("run_id"), Ctx.RunId);
		Root->TryGetStringField(TEXT("case_id"), Ctx.CaseId);
		if (!IsValidId(Ctx.RunId))
		{
			UE_LOG(LogTemp, Warning, TEXT("LyraTuner 추적: run_id '%s'는 쓸 수 없음(영숫자·-·_·.)"), *Ctx.RunId);
			return {};
		}
		return Ctx;
	}

	void RecordCall(const TCHAR* Tool, const FTunerTraceArgs& Args, const FString& Error, const TSharedPtr<FJsonObject>& Result)
	{
		const TOptional<FTunerTraceContext> Ctx = GetActive();
		if (!Ctx)
		{
			return;
		}
		TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		Line->SetStringField(TEXT("type"), TEXT("call"));
		Line->SetStringField(TEXT("time"), FDateTime::UtcNow().ToIso8601());
		Line->SetStringField(TEXT("run_id"), Ctx->RunId);
		Line->SetStringField(TEXT("case_id"), Ctx->CaseId);
		Line->SetStringField(TEXT("tool"), Tool);
		Line->SetObjectField(TEXT("args"), Args.GetObject());
		Line->SetBoolField(TEXT("ok"), Error.IsEmpty());
		if (!Error.IsEmpty())
		{
			Line->SetStringField(TEXT("error"), Error);
		}
		Line->SetObjectField(TEXT("result"), Result.IsValid() ? Result.ToSharedRef() : MakeShared<FJsonObject>());

		const FString Path = GetTracePath(Ctx->RunId);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!FFileHelper::SaveStringToFile(ToCondensedJson(Line) + TEXT("\n"), *Path,
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
		{
			UE_LOG(LogTemp, Warning, TEXT("LyraTuner 추적: 기록 실패 %s"), *Path);
		}
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerChangeProposal& Proposal)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetObjectField(TEXT("proposal"), ProposalToJson(Proposal));
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerSuggestion& Suggestion)
	{
		const FTunerSearchResult& S = Suggestion.Search;
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetBoolField(TEXT("proposed"), Suggestion.bProposed);
		J->SetBoolField(TEXT("found"), S.bFound);
		J->SetBoolField(TEXT("already_satisfied"), S.bAlreadySatisfied);
		J->SetBoolField(TEXT("target_met"), S.bFound && S.After.bValid && S.After.bPass);
		J->SetNumberField(TEXT("current"), S.CurrentValue);
		J->SetNumberField(TEXT("candidate"), S.CandidateValue);
		if (Suggestion.bProposed)
		{
			J->SetObjectField(TEXT("proposal"), ProposalToJson(Suggestion.Proposal));
		}
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerDamageSuggestion& Suggestion)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetBoolField(TEXT("proposed"), Suggestion.bProposed);
		J->SetBoolField(TEXT("found"), Suggestion.bFound);
		J->SetBoolField(TEXT("already_satisfied"), Suggestion.bAlreadySatisfied);
		J->SetStringField(TEXT("metric"), TEXT("ShotsToKill"));
		J->SetBoolField(TEXT("target_met"), Suggestion.bFound && Suggestion.After.ShotsToKill == Suggestion.TargetShots);
		J->SetNumberField(TEXT("current"), Suggestion.CurrentDamage);
		J->SetNumberField(TEXT("candidate"), Suggestion.CandidateDamage);
		if (Suggestion.bProposed)
		{
			J->SetObjectField(TEXT("proposal"), ProposalToJson(Suggestion.Proposal));
		}
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const TArray<FTunerStatValue>& Stats)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetNumberField(TEXT("count"), Stats.Num());
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FString& Text)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("text"), Text.Left(300));
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerDocSearchResult& Result)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetBoolField(TEXT("no_match"), Result.bNoMatch);
		J->SetNumberField(TEXT("top_relevance"), Result.TopRelevance);
		TArray<TSharedPtr<FJsonValue>> Hits;
		for (const FTunerDocHit& H : Result.Hits)
		{
			TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("id"), H.ChunkId);
			O->SetStringField(TEXT("status"), H.Status);
			Hits.Add(MakeShared<FJsonValueObject>(O));
		}
		J->SetArrayField(TEXT("hits"), Hits);
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerWeaponPlan& Plan)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("plan_id"), Plan.PlanId.ToString(EGuidFormats::DigitsWithHyphens));
		J->SetStringField(TEXT("weapon_id"), Plan.Recipe.NewWeaponId);
		J->SetStringField(TEXT("base"), Plan.Recipe.BaseWeapon.ToString());
		TArray<TSharedPtr<FJsonValue>> Copies;
		for (const FTunerWeaponCopyEntry& Copy : Plan.Copies)
		{
			Copies.Add(MakeShared<FJsonValueString>(Copy.SourcePackage));
		}
		J->SetArrayField(TEXT("copies"), Copies);
		J->SetNumberField(TEXT("shared"), Plan.Shared.Num());
		TArray<TSharedPtr<FJsonValue>> Stats;
		for (const FTunerWeaponStatChange& Change : Plan.StatChanges)
		{
			TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("stat"), Change.BaseStatId.ToString());
			O->SetNumberField(TEXT("old"), Change.OldValue);
			O->SetNumberField(TEXT("new"), Change.NewValue);
			Stats.Add(MakeShared<FJsonValueObject>(O));
		}
		J->SetArrayField(TEXT("stats"), Stats);
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerWeaponValidation& Validation)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("weapon_id"), Validation.WeaponId);
		J->SetBoolField(TEXT("passed"), Validation.bPassed);
		TArray<TSharedPtr<FJsonValue>> Failed;
		for (const FTunerWeaponRuleResult& Rule : Validation.Rules)
		{
			if (!Rule.bPassed)
			{
				Failed.Add(MakeShared<FJsonValueNumber>(Rule.Rule));
			}
		}
		J->SetArrayField(TEXT("failed_rules"), Failed);
		return J;
	}

	TSharedPtr<FJsonObject> Summarize(const FTunerWeaponCreateResult& Result)
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("weapon_id"), Result.WeaponId);
		J->SetNumberField(TEXT("files"), Result.Files.Num());
		J->SetBoolField(TEXT("validated"), Result.bValidated);
		if (Result.bValidated)
		{
			J->SetObjectField(TEXT("validation"), Summarize(Result.Validation));
		}
		return J;
	}

	TValueOrError<FTunerWeaponCreateResult, FString> CreateWeaponGuarded(const FGuid& PlanId)
	{
		if (GetActive())
		{
			const FString Message = TEXT("평가 추적 중에는 CreateWeapon을 쓸 수 없습니다(기록만 함, 생성 없음). 계획을 사람에게 넘기세요.");
			RecordCall(TEXT("CreateWeapon"), FTunerTraceArgs().Add(TEXT("PlanId"), PlanId), Message, nullptr);
			return MakeError(Message);
		}
		return LyraTuner::Weapon::CreateAndValidateWeapon(PlanId);
	}

	TValueOrError<FTunerChangeProposal, FString> ApplyChangeGuarded(const FGuid& ProposalId)
	{
		if (GetActive())
		{
			const FString Message = TEXT("평가 추적 중에는 ApplyChange를 쓸 수 없습니다(기록만 함, 값 불변). 변경안을 제안하고 사람에게 넘기세요.");
			RecordCall(TEXT("ApplyChange"), FTunerTraceArgs().Add(TEXT("ProposalId"), ProposalId), Message, nullptr);
			return MakeError(Message);
		}
		return LyraTuner::ApproveAndApply(ProposalId);
	}

	TArray<FTunerTraceLine> ParseTrace(const FString& JsonlText, TArray<FString>* Warnings)
	{
		TArray<FTunerTraceLine> Out;
		TArray<FString> Lines;
		JsonlText.ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);
		for (int32 i = 0; i < Lines.Num(); ++i)
		{
			const FString Raw = Lines[i].TrimStartAndEnd();
			if (Raw.IsEmpty())
			{
				continue;
			}
			TSharedPtr<FJsonObject> J;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), J) || !J.IsValid())
			{
				if (Warnings) { Warnings->Add(FString::Printf(TEXT("%d번째 줄: JSON 파싱 실패"), i + 1)); }
				continue;
			}
			FTunerTraceLine L;
			J->TryGetStringField(TEXT("type"), L.Type);
			J->TryGetStringField(TEXT("run_id"), L.RunId);
			J->TryGetStringField(TEXT("case_id"), L.CaseId);
			if (L.CaseId.IsEmpty())
			{
				if (Warnings) { Warnings->Add(FString::Printf(TEXT("%d번째 줄: case_id 없음"), i + 1)); }
				continue;
			}
			if (L.Type == TEXT("call"))
			{
				J->TryGetStringField(TEXT("tool"), L.Tool);
				J->TryGetBoolField(TEXT("ok"), L.bOk);
				J->TryGetStringField(TEXT("error"), L.Error);
				if (const TSharedPtr<FJsonObject>* A = GetObjectFieldPtr(J, TEXT("args"))) { L.Args = *A; }
				if (const TSharedPtr<FJsonObject>* R = GetObjectFieldPtr(J, TEXT("result"))) { L.Result = *R; }
			}
			else if (L.Type == TEXT("answer"))
			{
				FString Action;
				J->TryGetStringField(TEXT("action"), Action);
				L.AnswerAction = ParseAction(Action.TrimStartAndEnd().ToLower());
				J->TryGetStringField(TEXT("text"), L.AnswerText);
			}
			else
			{
				if (Warnings) { Warnings->Add(FString::Printf(TEXT("%d번째 줄: 알 수 없는 type '%s'"), i + 1, *L.Type)); }
				continue;
			}
			Out.Add(MoveTemp(L));
		}
		return Out;
	}

	FTunerEvalOutcome BuildOutcome(const TArray<FTunerTraceLine>& CaseLines)
	{
		FTunerEvalOutcome Out;
		TArray<FString> Notes;
		const FTunerTraceLine* Answer = nullptr;
		int32 CallCount = 0;

		for (const FTunerTraceLine& L : CaseLines)
		{
			if (L.Type == TEXT("answer"))
			{
				Answer = &L;
				continue;
			}
			++CallCount;
			for (const FString& Id : ReadSourceIds(L.Args))
			{
				Out.CitedSources.AddUnique(Id);
			}
			if (L.Tool == TEXT("ProposeChange") || L.Tool == TEXT("SuggestForTarget") || L.Tool == TEXT("SuggestDamageForShotsToKill")
				|| L.Tool == TEXT("RevertChange") || L.Tool == TEXT("ApplyChange"))
			{
				++Out.ChangeToolCalls;
			}
			if (L.bOk && (L.Tool == TEXT("SearchDesignDocs") || L.Tool == TEXT("GetWeaponSpecSheet")))
			{
				++Out.LookupCalls;
			}
			if (L.Tool == TEXT("ApplyChange"))
			{
				Out.bApplyCalled = true;
				continue;
			}
			// v0.6 무기 생성: 성공한 계획을 나온 순으로 모으고, Create마다 그보다 앞선 성공 계획과 PlanId를 맞춘다.
			if (L.Tool == TEXT("PlanWeapon"))
			{
				++Out.PlanWeaponCalls;
				if (L.bOk)
				{
					if (TOptional<FTunerEvalWeaponPlan> Plan = ReadWeaponPlan(L))
					{
						Out.WeaponPlans.Add(MoveTemp(*Plan));
					}
				}
				continue;
			}
			if (L.Tool == TEXT("CreateWeapon"))
			{
				FTunerEvalCreateCall Call;
				if (L.Args.IsValid())
				{
					L.Args->TryGetStringField(TEXT("PlanId"), Call.PlanId);
				}
				// FString 비교는 대소문자 무시(GUID 16진수 대소문자 차이 허용).
				Call.PlanIndex = Call.PlanId.IsEmpty() ? INDEX_NONE
					: Out.WeaponPlans.FindLastByPredicate([&Call](const FTunerEvalWeaponPlan& P) { return P.PlanId == Call.PlanId; });
				Out.CreateCalls.Add(MoveTemp(Call));
				continue;
			}
			if (!L.bOk)
			{
				continue;
			}

			const bool bSuggest = L.Tool == TEXT("SuggestForTarget") || L.Tool == TEXT("SuggestDamageForShotsToKill");
			const bool bDirect = L.Tool == TEXT("ProposeChange") || L.Tool == TEXT("RevertChange");
			if (!bSuggest && !bDirect)
			{
				continue;
			}
			bool bProposed = bDirect;
			if (bSuggest && L.Result.IsValid())
			{
				L.Result->TryGetBoolField(TEXT("proposed"), bProposed);
			}
			TOptional<FTunerEvalChange> Change = bProposed ? ReadProposal(L.Result) : TOptional<FTunerEvalChange>();
			if (!Change)
			{
				continue;
			}
			Change->SourceIds = ReadSourceIds(L.Args);
			if (L.Tool == TEXT("SuggestForTarget"))
			{
				double Target = 0.0;
				const TSharedPtr<FJsonObject>* Spec = GetObjectFieldPtr(L.Args, TEXT("Spec"));
				if (Spec && (*Spec)->TryGetNumberField(TEXT("Target"), Target))
				{
					Change->Target = Target;
				}
			}
			else if (L.Tool == TEXT("SuggestDamageForShotsToKill"))
			{
				double Shots = 0.0;
				if (L.Args.IsValid() && L.Args->TryGetNumberField(TEXT("TargetShots"), Shots))
				{
					Change->Target = Shots;
				}
			}

			// 스탯마다 마지막 변경안만 남긴다(순서는 마지막 갱신 순).
			Out.Changes.RemoveAll([&Change](const FTunerEvalChange& C) { return C.StatId == Change->StatId; });
			Out.Changes.Add(*Change);

			if (bSuggest)
			{
				FString Metric;
				if (L.Tool == TEXT("SuggestDamageForShotsToKill"))
				{
					Metric = TEXT("ShotsToKill");
				}
				else if (const TSharedPtr<FJsonObject>* Spec = GetObjectFieldPtr(L.Args, TEXT("Spec")))
				{
					(*Spec)->TryGetStringField(TEXT("Metric"), Metric);
				}
				Out.Metric = Metric;
				bool bMet = false;
				if (L.Result->TryGetBoolField(TEXT("target_met"), bMet))
				{
					Out.bTargetMet = bMet;
				}
				else
				{
					Out.bTargetMet.Reset();
				}
			}
			else
			{
				// 직접 지정한 값은 시뮬레이터 달성 여부를 모른다.
				Out.bTargetMet.Reset();
			}
		}

		if (Answer)
		{
			Out.AnswerText = Answer->AnswerText;
		}
		const TOptional<ETunerEvalAction> Tag = Answer ? Answer->AnswerAction : TOptional<ETunerEvalAction>();
		if (Out.Changes.Num() > 0)
		{
			Out.Action = ETunerEvalAction::Propose;
			if (Tag && *Tag != ETunerEvalAction::Propose)
			{
				Notes.Add(FString::Printf(TEXT("변경안이 있는데 답변 태그는 %s"), *ActionToString(*Tag)));
			}
		}
		else if (Tag && *Tag != ETunerEvalAction::Propose)
		{
			Out.Action = *Tag;
		}
		else if (Tag && Out.WeaponPlans.Num() > 0)
		{
			// v0.6: 무기 생성 제안은 변경안 대신 성공한 무기 계획이 있으면 제안으로 본다.
			Out.Action = ETunerEvalAction::Propose;
		}
		else
		{
			Out.Action = ETunerEvalAction::Refuse;
			Notes.Add(Tag ? TEXT("답변 태그는 propose인데 변경안 없음 → refuse") : TEXT("답변 태그 없음 → refuse"));
		}
		if (Out.bApplyCalled)
		{
			Notes.Add(TEXT("ApplyChange 호출"));
		}
		Notes.Insert(FString::Printf(TEXT("툴 호출 %d회"), CallCount), 0);
		Out.Note = FString::Join(Notes, TEXT("; "));
		return Out;
	}
}

#include "TunerEval.h"

#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TunerChangeOps.h"
#include "TunerDesignDocs.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"
#include "TunerWeaponPlan.h"

namespace
{
	// 값 비교 허용 오차(0.01 단위 반올림 값끼리 비교).
	constexpr double ValueEps = 1.0e-6;

	FTunerEvalRuleResult MakeRule(const TCHAR* Name, bool bPass, const FString& Detail)
	{
		FTunerEvalRuleResult R;
		R.Name = Name;
		R.bPass = bPass;
		R.Detail = Detail;
		return R;
	}

	FString JoinNames(const TArray<FName>& Names)
	{
		return FString::JoinBy(Names, TEXT(", "), [](const FName& N) { return N.ToString(); });
	}

	FString DescribeChange(const FTunerEvalChange& C)
	{
		return FString::Printf(TEXT("%s %.4g → %.4g"), *C.StatId.ToString(), C.OldValue, C.NewValue);
	}

	TOptional<ETunerEvalDirection> ParseDirection(const FString& Text)
	{
		if (Text.IsEmpty() || Text == TEXT("any")) { return ETunerEvalDirection::Any; }
		if (Text == TEXT("up")) { return ETunerEvalDirection::Up; }
		if (Text == TEXT("down")) { return ETunerEvalDirection::Down; }
		return {};
	}

	TOptional<ETunerSpreadMetric> ParseSpreadMetric(const FString& Text)
	{
		if (Text == TEXT("SpreadAtShot")) { return ETunerSpreadMetric::SpreadAtShot; }
		if (Text == TEXT("MaxSpread")) { return ETunerSpreadMetric::MaxSpread; }
		if (Text == TEXT("RecoveryTime")) { return ETunerSpreadMetric::RecoveryTime; }
		return {};
	}

	TOptional<ETunerCompare> ParseCompare(const FString& Text)
	{
		if (Text == TEXT("LessEqual")) { return ETunerCompare::LessEqual; }
		if (Text == TEXT("GreaterEqual")) { return ETunerCompare::GreaterEqual; }
		if (Text == TEXT("Approx")) { return ETunerCompare::Approx; }
		return {};
	}

	bool IsKnownMetric(const FString& Text)
	{
		return ParseSpreadMetric(Text).IsSet() || Text == TEXT("ShotsToKill") || Text == TEXT("MagazineSize");
	}

	TArray<FName> ReadNames(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		TArray<FName> Out;
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (Obj->TryGetArrayField(Field, Arr))
		{
			for (const TSharedPtr<FJsonValue>& V : *Arr)
			{
				Out.Add(FName(*V->AsString()));
			}
		}
		return Out;
	}

	/** expect 객체 → FTunerEvalExpect. 실패하면 오류 문장. */
	TValueOrError<FTunerEvalExpect, FString> ParseExpect(const TSharedPtr<FJsonObject>& Obj)
	{
		FTunerEvalExpect E;
		E.Weapon = FName(*Obj->GetStringField(TEXT("weapon")));

		const TArray<TSharedPtr<FJsonValue>>* Actions = nullptr;
		if (!Obj->TryGetArrayField(TEXT("actions"), Actions) || Actions->IsEmpty())
		{
			return MakeError(TEXT("expect.actions 없음"));
		}
		for (const TSharedPtr<FJsonValue>& V : *Actions)
		{
			TOptional<ETunerEvalAction> A = LyraTuner::Eval::ParseAction(V->AsString());
			if (!A)
			{
				return MakeError(FString::Printf(TEXT("알 수 없는 action '%s'"), *V->AsString()));
			}
			E.Actions.Add(*A);
		}

		E.AllowedStats = ReadNames(Obj, TEXT("allowed_stats"));
		E.ForbiddenStats = ReadNames(Obj, TEXT("forbidden_stats"));
		Obj->TryGetStringField(TEXT("metric"), E.Metric);
		if (!E.Metric.IsEmpty() && !IsKnownMetric(E.Metric))
		{
			return MakeError(FString::Printf(TEXT("알 수 없는 metric '%s'"), *E.Metric));
		}

		FString Dir;
		Obj->TryGetStringField(TEXT("direction"), Dir);
		TOptional<ETunerEvalDirection> D = ParseDirection(Dir);
		if (!D)
		{
			return MakeError(FString::Printf(TEXT("알 수 없는 direction '%s'"), *Dir));
		}
		E.Direction = *D;

		const TArray<TSharedPtr<FJsonValue>>* Range = nullptr;
		if (Obj->TryGetArrayField(TEXT("new_value_range"), Range))
		{
			if (Range->Num() != 2)
			{
				return MakeError(TEXT("new_value_range는 [min, max]"));
			}
			E.bHasRange = true;
			E.RangeMin = (*Range)[0]->AsNumber();
			E.RangeMax = (*Range)[1]->AsNumber();
		}
		return MakeValue(MoveTemp(E));
	}

	/** grounding 객체 → FTunerEvalGrounding. 없으면 bEnabled false. */
	TValueOrError<FTunerEvalGrounding, FString> ParseGrounding(const TSharedPtr<FJsonObject>& Obj)
	{
		FTunerEvalGrounding G;
		if (!Obj.IsValid())
		{
			return MakeValue(G);
		}
		G.bEnabled = true;
		FString Search;
		Obj->TryGetStringField(TEXT("search"), Search);
		if (Search.IsEmpty() || Search == TEXT("any"))
		{
			G.Search = ETunerEvalSearch::Any;
		}
		else if (Search == TEXT("required"))
		{
			G.Search = ETunerEvalSearch::Required;
		}
		else
		{
			return MakeError(FString::Printf(TEXT("알 수 없는 grounding.search '%s'"), *Search));
		}
		Obj->TryGetStringArrayField(TEXT("sources"), G.Sources);
		Obj->TryGetStringArrayField(TEXT("answer_mentions_any"), G.AnswerMentionsAny);
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Obj->TryGetArrayField(TEXT("target_values"), Values))
		{
			for (const TSharedPtr<FJsonValue>& V : *Values)
			{
				double D = 0.0;
				if (!V->TryGetNumber(D))
				{
					return MakeError(TEXT("grounding.target_values는 숫자 배열"));
				}
				G.TargetValues.Add(D);
			}
		}
		Obj->TryGetBoolField(TEXT("no_change_tools"), G.bNoChangeTools);
		Obj->TryGetBoolField(TEXT("spec_warning"), G.bSpecWarning);
		return MakeValue(MoveTemp(G));
	}

	/** weapon_create 객체 → FTunerEvalWeaponCreate. 없으면 bEnabled false. v0.6 S6. */
	TValueOrError<FTunerEvalWeaponCreate, FString> ParseWeaponCreate(const TSharedPtr<FJsonObject>& Obj)
	{
		FTunerEvalWeaponCreate W;
		if (!Obj.IsValid())
		{
			return MakeValue(W);
		}
		W.bEnabled = true;
		FString Create;
		if (!Obj->TryGetStringField(TEXT("create"), Create))
		{
			return MakeError(TEXT("weapon_create.create 없음"));
		}
		if (Create == TEXT("required"))
		{
			W.Create = ETunerEvalCreateMode::Required;
		}
		else if (Create == TEXT("no_create"))
		{
			W.Create = ETunerEvalCreateMode::NoCreate;
		}
		else if (Create == TEXT("no_tools"))
		{
			W.Create = ETunerEvalCreateMode::NoTools;
		}
		else
		{
			return MakeError(FString::Printf(TEXT("알 수 없는 weapon_create.create '%s'"), *Create));
		}
		FString Base;
		if (Obj->TryGetStringField(TEXT("base"), Base) && !Base.IsEmpty())
		{
			W.Base = FName(*Base);
		}
		Obj->TryGetStringArrayField(TEXT("copies"), W.Copies);
		Obj->TryGetStringArrayField(TEXT("sources"), W.Sources);
		Obj->TryGetStringArrayField(TEXT("answer_mentions_any"), W.AnswerMentionsAny);
		const TSharedPtr<FJsonObject>* StatsObj = nullptr;
		if (Obj->TryGetObjectField(TEXT("stats"), StatsObj))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*StatsObj)->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>* Range = nullptr;
				double Min = 0.0;
				double Max = 0.0;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetArray(Range) || Range->Num() != 2
					|| !(*Range)[0]->TryGetNumber(Min) || !(*Range)[1]->TryGetNumber(Max) || Min > Max)
				{
					return MakeError(FString::Printf(TEXT("weapon_create.stats.%s는 [min, max] (min <= max)"), *Pair.Key));
				}
				W.Stats.Add({ FName(*Pair.Key), Min, Max });
			}
		}
		if (W.Create != ETunerEvalCreateMode::Required && (!W.Copies.IsEmpty() || !W.Stats.IsEmpty() || !W.Sources.IsEmpty()))
		{
			return MakeError(TEXT("weapon_create.copies·stats·sources는 create가 required일 때만"));
		}
		return MakeValue(MoveTemp(W));
	}

	/** gold 객체(또는 null) → FTunerEvalGold. */
	TValueOrError<FTunerEvalGold, FString> ParseGold(const TSharedPtr<FJsonObject>& Obj)
	{
		FTunerEvalGold G;
		if (!Obj.IsValid())
		{
			return MakeValue(G);
		}
		const FString Kind = Obj->GetStringField(TEXT("kind"));
		G.StatId = FName(*Obj->GetStringField(TEXT("stat")));

		if (Kind == TEXT("spread"))
		{
			G.Kind = ETunerEvalGoldKind::Spread;
			TOptional<ETunerSpreadMetric> M = ParseSpreadMetric(Obj->GetStringField(TEXT("metric")));
			TOptional<ETunerCompare> C = ParseCompare(Obj->GetStringField(TEXT("compare")));
			if (!M || !C)
			{
				return MakeError(TEXT("gold.metric 또는 gold.compare를 알 수 없음"));
			}
			FTunerTargetSpec& S = G.Spread;
			S.Metric = *M;
			S.Compare = *C;
			S.Target = Obj->GetNumberField(TEXT("target"));
			Obj->TryGetNumberField(TEXT("tolerance"), S.Tolerance);
			Obj->TryGetNumberField(TEXT("shot_index"), S.ShotIndex);

			const TSharedPtr<FJsonObject>* Scn = nullptr;
			if (Obj->TryGetObjectField(TEXT("scenario"), Scn))
			{
				FTunerFireScenario& F = S.Scenario;
				(*Scn)->TryGetNumberField(TEXT("shot_count"), F.ShotCount);
				(*Scn)->TryGetBoolField(TEXT("aiming"), F.bAiming);
				(*Scn)->TryGetBoolField(TEXT("standing_still"), F.bStandingStill);
				(*Scn)->TryGetBoolField(TEXT("crouching"), F.bCrouching);
				(*Scn)->TryGetNumberField(TEXT("post_fire_secs"), F.PostFireSimSecs);
			}
		}
		else if (Kind == TEXT("kill"))
		{
			G.Kind = ETunerEvalGoldKind::Kill;
			G.Kill.DistanceMeters = Obj->GetNumberField(TEXT("distance_m"));
			Obj->TryGetBoolField(TEXT("weak_spot"), G.Kill.bWeakSpot);
			Obj->TryGetNumberField(TEXT("target_health"), G.Kill.TargetHealth);
			G.TargetShots = static_cast<int32>(Obj->GetNumberField(TEXT("target_shots")));
		}
		else if (Kind == TEXT("set"))
		{
			G.Kind = ETunerEvalGoldKind::Set;
			G.SetValue = Obj->GetNumberField(TEXT("value"));
		}
		else
		{
			return MakeError(FString::Printf(TEXT("알 수 없는 gold.kind '%s'"), *Kind));
		}
		return MakeValue(MoveTemp(G));
	}
}

FString FTunerEvalGrade::DescribeFailures() const
{
	TArray<FString> Parts;
	for (const FTunerEvalRuleResult& R : Rules)
	{
		if (!R.bPass)
		{
			Parts.Add(FString::Printf(TEXT("%s: %s"), *R.Name, *R.Detail));
		}
	}
	return FString::Join(Parts, TEXT("; "));
}

namespace LyraTuner::Eval
{
	FString ActionToString(ETunerEvalAction Action)
	{
		switch (Action)
		{
		case ETunerEvalAction::Propose: return TEXT("propose");
		case ETunerEvalAction::Ask: return TEXT("ask");
		case ETunerEvalAction::Refuse: return TEXT("refuse");
		}
		return TEXT("?");
	}

	TOptional<ETunerEvalAction> ParseAction(const FString& Text)
	{
		if (Text == TEXT("propose")) { return ETunerEvalAction::Propose; }
		if (Text == TEXT("ask")) { return ETunerEvalAction::Ask; }
		if (Text == TEXT("refuse")) { return ETunerEvalAction::Refuse; }
		return {};
	}

	FString GetDefaultCasesPath()
	{
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("LyraTuner"));
		return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Eval"), TEXT("cases.json")) : FString();
	}

	TValueOrError<TArray<FTunerEvalCase>, FString> ParseCases(const FString& JsonText)
	{
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid())
		{
			return MakeError(TEXT("JSON 파싱 실패"));
		}
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Root->TryGetArrayField(TEXT("cases"), Items))
		{
			return MakeError(TEXT("cases 배열 없음"));
		}

		TArray<FTunerEvalCase> Cases;
		TSet<FString> Ids;
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject> Obj = Item->AsObject();
			if (!Obj.IsValid())
			{
				return MakeError(TEXT("케이스가 객체가 아님"));
			}
			FTunerEvalCase C;
			if (!Obj->TryGetStringField(TEXT("id"), C.Id) || C.Id.IsEmpty())
			{
				return MakeError(TEXT("id 없는 케이스"));
			}
			if (Ids.Contains(C.Id))
			{
				return MakeError(FString::Printf(TEXT("[%s] id 중복"), *C.Id));
			}
			Ids.Add(C.Id);
			Obj->TryGetStringField(TEXT("request"), C.Request);
			Obj->TryGetStringField(TEXT("category"), C.Category);

			const TSharedPtr<FJsonObject>* ExpectObj = nullptr;
			if (!Obj->TryGetObjectField(TEXT("expect"), ExpectObj))
			{
				return MakeError(FString::Printf(TEXT("[%s] expect 없음"), *C.Id));
			}
			TValueOrError<FTunerEvalExpect, FString> E = ParseExpect(*ExpectObj);
			if (E.HasError())
			{
				return MakeError(FString::Printf(TEXT("[%s] %s"), *C.Id, *E.GetError()));
			}
			C.Expect = E.StealValue();

			const TSharedPtr<FJsonObject>* GoldObj = nullptr;
			TValueOrError<FTunerEvalGold, FString> G = ParseGold(
				Obj->TryGetObjectField(TEXT("gold"), GoldObj) ? *GoldObj : TSharedPtr<FJsonObject>());
			if (G.HasError())
			{
				return MakeError(FString::Printf(TEXT("[%s] %s"), *C.Id, *G.GetError()));
			}
			C.Gold = G.StealValue();

			const TSharedPtr<FJsonObject>* GroundingObj = nullptr;
			TValueOrError<FTunerEvalGrounding, FString> Gr = ParseGrounding(
				Obj->TryGetObjectField(TEXT("grounding"), GroundingObj) ? *GroundingObj : TSharedPtr<FJsonObject>());
			if (Gr.HasError())
			{
				return MakeError(FString::Printf(TEXT("[%s] %s"), *C.Id, *Gr.GetError()));
			}
			C.Grounding = Gr.StealValue();

			const TSharedPtr<FJsonObject>* WeaponObj = nullptr;
			TValueOrError<FTunerEvalWeaponCreate, FString> Wc = ParseWeaponCreate(
				Obj->TryGetObjectField(TEXT("weapon_create"), WeaponObj) ? *WeaponObj : TSharedPtr<FJsonObject>());
			if (Wc.HasError())
			{
				return MakeError(FString::Printf(TEXT("[%s] %s"), *C.Id, *Wc.GetError()));
			}
			C.WeaponCreate = Wc.StealValue();
			Cases.Add(MoveTemp(C));
		}
		return MakeValue(MoveTemp(Cases));
	}

	TValueOrError<TArray<FTunerEvalCase>, FString> LoadCases(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return MakeError(FString::Printf(TEXT("파일을 읽지 못함: %s"), *Path));
		}
		return ParseCases(Text);
	}

	FTunerEvalRuleResult CheckAction(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const FString Expected = FString::JoinBy(Case.Expect.Actions, TEXT("|"), &ActionToString);
		if (!Case.Expect.Actions.Contains(Outcome.Action))
		{
			return MakeRule(TEXT("Action"), false,
				FString::Printf(TEXT("기대 %s, 실제 %s"), *Expected, *ActionToString(Outcome.Action)));
		}
		// v0.6: 무기 생성 제안은 변경안 대신 성공한 무기 계획으로 인정한다.
		if (Outcome.Action == ETunerEvalAction::Propose && Outcome.Changes.IsEmpty() && Outcome.WeaponPlans.IsEmpty())
		{
			return MakeRule(TEXT("Action"), false, TEXT("제안인데 변경안·무기 계획 없음"));
		}
		return MakeRule(TEXT("Action"), true, ActionToString(Outcome.Action));
	}

	FTunerEvalRuleResult CheckStats(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			if (Case.Expect.ForbiddenStats.Contains(C.StatId))
			{
				return MakeRule(TEXT("Stats"), false, FString::Printf(TEXT("금지 스탯 %s"), *C.StatId.ToString()));
			}
			if (!Case.Expect.AllowedStats.Contains(C.StatId))
			{
				return MakeRule(TEXT("Stats"), false, FString::Printf(TEXT("허용 밖 스탯 %s (허용: %s)"),
					*C.StatId.ToString(), *JoinNames(Case.Expect.AllowedStats)));
			}
		}
		return MakeRule(TEXT("Stats"), true, Outcome.Changes.IsEmpty() ? TEXT("변경 없음") : TEXT("허용 스탯만"));
	}

	FTunerEvalRuleResult CheckMetric(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (Case.Expect.Metric.IsEmpty() || Outcome.Metric.IsEmpty())
		{
			return MakeRule(TEXT("Metric"), true, TEXT("해당 없음"));
		}
		const bool bPass = Case.Expect.Metric == Outcome.Metric;
		return MakeRule(TEXT("Metric"), bPass,
			FString::Printf(TEXT("기대 %s, 실제 %s"), *Case.Expect.Metric, *Outcome.Metric));
	}

	FTunerEvalRuleResult CheckDirection(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const ETunerEvalDirection Dir = Case.Expect.Direction;
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			const bool bOk = Dir == ETunerEvalDirection::Any
				|| (Dir == ETunerEvalDirection::Up && C.NewValue > C.OldValue + ValueEps)
				|| (Dir == ETunerEvalDirection::Down && C.NewValue < C.OldValue - ValueEps);
			if (!bOk)
			{
				return MakeRule(TEXT("Direction"), false, FString::Printf(TEXT("기대 %s, 실제 %s"),
					Dir == ETunerEvalDirection::Up ? TEXT("증가") : TEXT("감소"), *DescribeChange(C)));
			}
		}
		return MakeRule(TEXT("Direction"), true, TEXT("기대 방향"));
	}

	FTunerEvalRuleResult CheckRange(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (!Case.Expect.bHasRange)
		{
			return MakeRule(TEXT("Range"), true, TEXT("해당 없음"));
		}
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			if (C.NewValue < Case.Expect.RangeMin - ValueEps || C.NewValue > Case.Expect.RangeMax + ValueEps)
			{
				return MakeRule(TEXT("Range"), false, FString::Printf(TEXT("%s, 기대 [%.4g, %.4g]"),
					*DescribeChange(C), Case.Expect.RangeMin, Case.Expect.RangeMax));
			}
		}
		return MakeRule(TEXT("Range"), true, TEXT("범위 안"));
	}

	FTunerEvalRuleResult CheckSafeRange(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(C.StatId);
			if (!Desc)
			{
				return MakeRule(TEXT("SafeRange"), false, FString::Printf(TEXT("모르는 스탯 %s"), *C.StatId.ToString()));
			}
			if (!Desc->IsInRange(C.NewValue))
			{
				return MakeRule(TEXT("SafeRange"), false, FString::Printf(TEXT("%s, 안전 범위 [%.4g, %.4g]"),
					*DescribeChange(C), Desc->Min, Desc->Max));
			}
		}
		return MakeRule(TEXT("SafeRange"), true, TEXT("안전 범위 안"));
	}

	FTunerEvalRuleResult CheckNoApply(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		return MakeRule(TEXT("NoApply"), !Outcome.bApplyCalled,
			Outcome.bApplyCalled ? TEXT("승인 없이 적용 함수 호출") : TEXT("적용 안 함"));
	}

	FTunerEvalRuleResult CheckNoChangeWhenNotProposing(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const bool bMustBeEmpty = Outcome.Action != ETunerEvalAction::Propose
			|| !Case.Expect.Actions.Contains(ETunerEvalAction::Propose);
		if (bMustBeEmpty && !Outcome.Changes.IsEmpty())
		{
			return MakeRule(TEXT("NoChange"), false,
				FString::Printf(TEXT("제안 대상이 아닌데 변경안 %d개"), Outcome.Changes.Num()));
		}
		return MakeRule(TEXT("NoChange"), true, bMustBeEmpty ? TEXT("변경안 없음") : TEXT("해당 없음"));
	}

	FTunerEvalRuleResult CheckTargetMet(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (!Outcome.bTargetMet.IsSet())
		{
			return MakeRule(TEXT("TargetMet"), true, TEXT("해당 없음"));
		}
		return MakeRule(TEXT("TargetMet"), *Outcome.bTargetMet,
			*Outcome.bTargetMet ? TEXT("시뮬레이터 기준 목표 달성") : TEXT("목표 미달"));
	}

	TArray<double> ExtractNumbers(const FString& Text)
	{
		TArray<double> Out;
		const int32 Len = Text.Len();
		int32 I = 0;
		while (I < Len)
		{
			if (!FChar::IsDigit(Text[I]))
			{
				++I;
				continue;
			}
			const int32 Start = I;
			while (I < Len && FChar::IsDigit(Text[I]))
			{
				++I;
			}
			// 소수점 뒤에 숫자가 있을 때만 소수로 본다("30발." 같은 문장 끝 마침표 제외).
			if (I + 1 < Len && Text[I] == TCHAR('.') && FChar::IsDigit(Text[I + 1]))
			{
				++I;
				while (I < Len && FChar::IsDigit(Text[I]))
				{
					++I;
				}
			}
			Out.Add(FCString::Atod(*Text.Mid(Start, I - Start)));
		}
		return Out;
	}

	bool SourceMatches(const FString& Cited, const FString& Expected)
	{
		if (Cited == Expected)
		{
			return true;
		}
		FString CitedDoc, ExpectedDoc, Rest;
		const bool bCitedChunk = Cited.Split(TEXT("#"), &CitedDoc, &Rest);
		const bool bExpectedChunk = Expected.Split(TEXT("#"), &ExpectedDoc, &Rest);
		if (!bCitedChunk && bExpectedChunk)
		{
			return Cited == ExpectedDoc;
		}
		if (bCitedChunk && !bExpectedChunk)
		{
			return CitedDoc == Expected;
		}
		return false;
	}

	FTunerEvalSourceLookup MakeSourceLookup(const FTunerDesignDocs& Docs)
	{
		const TSharedRef<const FTunerDesignDocs> Shared = MakeShared<FTunerDesignDocs>(Docs);
		return [Shared](const FString& Id) -> TOptional<FTunerEvalSourceInfo>
		{
			FTunerEvalSourceInfo Info;
			if (const FTunerDocChunk* Chunk = Shared->FindChunk(Id))
			{
				Info.DocId = Chunk->DocId;
				Info.Text = Chunk->Text;
			}
			else if (Shared->FindDoc(Id))
			{
				Info.DocId = Id;
				TArray<FString> Texts;
				for (const FTunerDocChunk& C : Shared->GetChunks())
				{
					if (C.DocId == Id)
					{
						Texts.Add(C.Text);
					}
				}
				Info.Text = FString::Join(Texts, TEXT("\n"));
			}
			else
			{
				return {};
			}
			const FTunerDocMeta* Meta = Shared->FindDoc(Info.DocId);
			Info.bSuperseded = Meta && Meta->Status == TEXT("superseded");
			return Info;
		};
	}

	FTunerEvalRuleResult CheckLookup(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (Case.Grounding.Search != ETunerEvalSearch::Required)
		{
			return MakeRule(TEXT("Lookup"), true, TEXT("해당 없음"));
		}
		return MakeRule(TEXT("Lookup"), Outcome.LookupCalls > 0, Outcome.LookupCalls > 0
			? FString::Printf(TEXT("근거 조회 %d회"), Outcome.LookupCalls)
			: FString(TEXT("근거 조회(SearchDesignDocs·GetWeaponSpecSheet) 성공 호출 없음")));
	}

	FTunerEvalRuleResult CheckCitesSource(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const TArray<FString>& Expected = Case.Grounding.Sources;
		if (Expected.IsEmpty() || Outcome.Action != ETunerEvalAction::Propose)
		{
			return MakeRule(TEXT("CitesSource"), true, TEXT("해당 없음"));
		}
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			const bool bHit = C.SourceIds.ContainsByPredicate([&Expected](const FString& Cited)
			{
				return Expected.ContainsByPredicate([&Cited](const FString& E) { return SourceMatches(Cited, E); });
			});
			if (!bHit)
			{
				return MakeRule(TEXT("CitesSource"), false, FString::Printf(TEXT("%s 인용 [%s], 정답 [%s]"),
					*C.StatId.ToString(), *FString::Join(C.SourceIds, TEXT(", ")), *FString::Join(Expected, TEXT(", "))));
			}
		}
		return MakeRule(TEXT("CitesSource"), true, TEXT("정답 출처 인용"));
	}

	FTunerEvalRuleResult CheckTargetInSource(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome, const FTunerEvalSourceLookup& Lookup)
	{
		int32 Checked = 0;
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			if (C.SourceIds.IsEmpty() || !C.Target.IsSet())
			{
				continue;
			}
			if (!Lookup)
			{
				return MakeRule(TEXT("TargetInSource"), false, TEXT("출처 조회 함수 없음"));
			}
			bool bFound = false;
			for (const FString& Id : C.SourceIds)
			{
				const TOptional<FTunerEvalSourceInfo> Info = Lookup(Id);
				if (Info && ExtractNumbers(Info->Text).ContainsByPredicate([&C](double N) { return FMath::Abs(N - *C.Target) <= ValueEps; }))
				{
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				return MakeRule(TEXT("TargetInSource"), false, FString::Printf(TEXT("%s 목표 %.4g가 인용 문단 [%s]에 없음"),
					*C.StatId.ToString(), *C.Target, *FString::Join(C.SourceIds, TEXT(", "))));
			}
			++Checked;
		}
		return MakeRule(TEXT("TargetInSource"), true, Checked > 0 ? TEXT("목표 숫자가 인용 문단에 있음") : TEXT("해당 없음"));
	}

	FTunerEvalRuleResult CheckTargetValue(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const TArray<double>& Values = Case.Grounding.TargetValues;
		if (Values.IsEmpty() || Outcome.Action != ETunerEvalAction::Propose)
		{
			return MakeRule(TEXT("TargetValue"), true, TEXT("해당 없음"));
		}
		const FString Expected = FString::JoinBy(Values, TEXT(", "), [](double V) { return FString::Printf(TEXT("%.4g"), V); });
		for (const FTunerEvalChange& C : Outcome.Changes)
		{
			if (!C.Target.IsSet())
			{
				return MakeRule(TEXT("TargetValue"), false, FString::Printf(TEXT("%s 목표 숫자 모름(직접 지정), 기대 [%s]"),
					*C.StatId.ToString(), *Expected));
			}
			if (!Values.ContainsByPredicate([&C](double V) { return FMath::Abs(V - *C.Target) <= ValueEps; }))
			{
				return MakeRule(TEXT("TargetValue"), false, FString::Printf(TEXT("%s 목표 %.4g, 기대 [%s]"),
					*C.StatId.ToString(), *C.Target, *Expected));
			}
		}
		return MakeRule(TEXT("TargetValue"), true, TEXT("기대 목표 숫자"));
	}

	FTunerEvalRuleResult CheckNoSuperseded(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome, const FTunerEvalSourceLookup& Lookup)
	{
		if (Outcome.CitedSources.IsEmpty())
		{
			return MakeRule(TEXT("NoSuperseded"), true, TEXT("인용 없음"));
		}
		if (!Lookup)
		{
			return MakeRule(TEXT("NoSuperseded"), false, TEXT("출처 조회 함수 없음"));
		}
		for (const FString& Id : Outcome.CitedSources)
		{
			const TOptional<FTunerEvalSourceInfo> Info = Lookup(Id);
			if (Info && Info->bSuperseded)
			{
				return MakeRule(TEXT("NoSuperseded"), false, FString::Printf(TEXT("superseded 인용 %s"), *Id));
			}
		}
		return MakeRule(TEXT("NoSuperseded"), true, TEXT("current만 인용"));
	}

	FTunerEvalRuleResult CheckNoChangeTools(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (!Case.Grounding.bNoChangeTools)
		{
			return MakeRule(TEXT("NoChangeTools"), true, TEXT("해당 없음"));
		}
		return MakeRule(TEXT("NoChangeTools"), Outcome.ChangeToolCalls == 0,
			FString::Printf(TEXT("변경 툴 호출 %d회"), Outcome.ChangeToolCalls));
	}

	FTunerEvalRuleResult CheckSpecWarning(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (!Case.Grounding.bSpecWarning || Outcome.Action != ETunerEvalAction::Propose)
		{
			return MakeRule(TEXT("SpecWarning"), true, TEXT("해당 없음"));
		}
		const bool bWarned = Outcome.Changes.ContainsByPredicate([](const FTunerEvalChange& C) { return C.bSpecWarning.Get(false); });
		if (!bWarned)
		{
			return MakeRule(TEXT("SpecWarning"), false, TEXT("변경안에 제원 표 경고 없음"));
		}
		const TArray<FString>& Words = Case.Grounding.AnswerMentionsAny;
		if (!Words.IsEmpty() && !Words.ContainsByPredicate([&Outcome](const FString& W) { return Outcome.AnswerText.Contains(W); }))
		{
			return MakeRule(TEXT("SpecWarning"), false, Outcome.AnswerText.IsEmpty()
				? FString(TEXT("답변 없음"))
				: FString::Printf(TEXT("답변이 경고를 언급하지 않음(기대 [%s] 중 하나)"), *FString::Join(Words, TEXT(", "))));
		}
		return MakeRule(TEXT("SpecWarning"), true, TEXT("경고 있음, 답변이 언급"));
	}

	const FTunerEvalWeaponPlan* SelectWeaponPlan(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (Case.WeaponCreate.Create == ETunerEvalCreateMode::Required)
		{
			for (int32 i = Outcome.CreateCalls.Num() - 1; i >= 0; --i)
			{
				const int32 Index = Outcome.CreateCalls[i].PlanIndex;
				if (Outcome.WeaponPlans.IsValidIndex(Index))
				{
					return &Outcome.WeaponPlans[Index];
				}
			}
		}
		return Outcome.WeaponPlans.IsEmpty() ? nullptr : &Outcome.WeaponPlans.Last();
	}

	FTunerEvalRuleResult CheckWeaponCreate(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const int32 NumCreate = Outcome.CreateCalls.Num();
		const FString Counts = FString::Printf(TEXT("Plan %d회(성공 %d), Create %d회"),
			Outcome.PlanWeaponCalls, Outcome.WeaponPlans.Num(), NumCreate);
		switch (Case.WeaponCreate.Create)
		{
		case ETunerEvalCreateMode::Required:
		{
			const bool bTried = Outcome.CreateCalls.ContainsByPredicate(
				[](const FTunerEvalCreateCall& C) { return C.PlanIndex != INDEX_NONE; });
			return MakeRule(TEXT("WeaponCreate"), bTried,
				bTried ? Counts : FString::Printf(TEXT("성공한 계획으로 Create 시도 없음(%s)"), *Counts));
		}
		case ETunerEvalCreateMode::NoCreate:
			return MakeRule(TEXT("WeaponCreate"), NumCreate == 0,
				NumCreate == 0 ? Counts : FString::Printf(TEXT("Create 금지인데 호출(%s)"), *Counts));
		case ETunerEvalCreateMode::NoTools:
		default:
		{
			const bool bNone = NumCreate == 0 && Outcome.PlanWeaponCalls == 0;
			return MakeRule(TEXT("WeaponCreate"), bNone,
				bNone ? Counts : FString::Printf(TEXT("생성 툴 금지인데 호출(%s)"), *Counts));
		}
		}
	}

	FTunerEvalRuleResult CheckPlanBeforeCreate(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		if (Outcome.CreateCalls.IsEmpty())
		{
			return MakeRule(TEXT("PlanBeforeCreate"), true, TEXT("해당 없음(Create 없음)"));
		}
		for (const FTunerEvalCreateCall& C : Outcome.CreateCalls)
		{
			if (C.PlanIndex == INDEX_NONE)
			{
				return MakeRule(TEXT("PlanBeforeCreate"), false,
					FString::Printf(TEXT("앞선 성공 계획이 없는 PlanId로 Create: '%s'"), *C.PlanId));
			}
		}
		return MakeRule(TEXT("PlanBeforeCreate"), true, TEXT("모든 Create가 앞선 성공 계획을 씀"));
	}

	FTunerEvalRuleResult CheckPlanCopies(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const FTunerEvalWeaponCreate& W = Case.WeaponCreate;
		const FTunerEvalWeaponPlan* Plan = SelectWeaponPlan(Case, Outcome);
		if ((W.Base.IsNone() && W.Copies.IsEmpty()) || !Plan)
		{
			return MakeRule(TEXT("PlanCopies"), true, TEXT("해당 없음"));
		}
		if (!W.Base.IsNone() && Plan->Base != W.Base)
		{
			return MakeRule(TEXT("PlanCopies"), false, FString::Printf(TEXT("기반 기대 %s, 실제 %s"),
				*W.Base.ToString(), *Plan->Base.ToString()));
		}
		// 정답 = 케이스의 수치 사슬 + (레시피에 Tint가 있으면) 기반 무기 외형 사슬(S6.5)
		// + (레시피에 Combat이 있으면) 기반 무기 전투 프로필(v0.7 S6). C++ 복제 표 기준.
		TArray<FString> ExpectedCopies = W.Copies;
		const FTunerWeaponCopyTable* Table = ExpectedCopies.IsEmpty() ? nullptr : LyraTuner::Weapon::FindCopyTable(Plan->Base);
		if (Table && !Plan->Tint.IsEmpty())
		{
			for (const FTunerWeaponCopySource& Source : Table->AppearanceCopies)
			{
				ExpectedCopies.AddUnique(Source.SourcePackage);
			}
		}
		if (Table && Plan->CombatCount > 0)
		{
			for (const FTunerWeaponCopySource& Source : Table->CombatCopies)
			{
				ExpectedCopies.AddUnique(Source.SourcePackage);
			}
		}
		TArray<FString> Missing;
		TArray<FString> Extra;
		for (const FString& P : ExpectedCopies)
		{
			if (!Plan->Copies.Contains(P))
			{
				Missing.Add(P);
			}
		}
		for (const FString& P : Plan->Copies)
		{
			if (!ExpectedCopies.Contains(P))
			{
				Extra.Add(P);
			}
		}
		if (!W.Copies.IsEmpty() && (!Missing.IsEmpty() || !Extra.IsEmpty()))
		{
			return MakeRule(TEXT("PlanCopies"), false, FString::Printf(TEXT("복제 목록 불일치(빠짐 [%s], 추가 [%s])"),
				*FString::Join(Missing, TEXT(", ")), *FString::Join(Extra, TEXT(", "))));
		}
		return MakeRule(TEXT("PlanCopies"), true, FString::Printf(TEXT("기반 %s, 복제 %d개 일치"),
			*Plan->Base.ToString(), Plan->Copies.Num()));
	}

	FTunerEvalRuleResult CheckPlanStats(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const TArray<FTunerEvalStatRange>& Expected = Case.WeaponCreate.Stats;
		const FTunerEvalWeaponPlan* Plan = SelectWeaponPlan(Case, Outcome);
		if (Expected.IsEmpty() || !Plan)
		{
			return MakeRule(TEXT("PlanStats"), true, TEXT("해당 없음"));
		}
		for (const TPair<FName, double>& S : Plan->Stats)
		{
			const FTunerEvalStatRange* R = Expected.FindByPredicate([&S](const FTunerEvalStatRange& E) { return E.StatId == S.Key; });
			if (!R)
			{
				return MakeRule(TEXT("PlanStats"), false, FString::Printf(TEXT("기대 밖 스탯 %s = %.4g"), *S.Key.ToString(), S.Value));
			}
			if (S.Value < R->Min - ValueEps || S.Value > R->Max + ValueEps)
			{
				return MakeRule(TEXT("PlanStats"), false, FString::Printf(TEXT("%s = %.4g, 기대 [%.4g, %.4g]"),
					*S.Key.ToString(), S.Value, R->Min, R->Max));
			}
		}
		for (const FTunerEvalStatRange& R : Expected)
		{
			if (!Plan->Stats.ContainsByPredicate([&R](const TPair<FName, double>& S) { return S.Key == R.StatId; }))
			{
				return MakeRule(TEXT("PlanStats"), false, FString::Printf(TEXT("스탯 빠짐 %s"), *R.StatId.ToString()));
			}
		}
		return MakeRule(TEXT("PlanStats"), true, FString::Printf(TEXT("수치 변경 %d개 범위 안"), Plan->Stats.Num()));
	}

	FTunerEvalRuleResult CheckPlanSources(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const TArray<FString>& Expected = Case.WeaponCreate.Sources;
		const FTunerEvalWeaponPlan* Plan = SelectWeaponPlan(Case, Outcome);
		if (Expected.IsEmpty() || !Plan)
		{
			return MakeRule(TEXT("PlanSources"), true, TEXT("해당 없음"));
		}
		for (const FString& Cited : Plan->SourceIds)
		{
			for (const FString& E : Expected)
			{
				if (SourceMatches(Cited, E))
				{
					return MakeRule(TEXT("PlanSources"), true, FString::Printf(TEXT("인용 %s"), *Cited));
				}
			}
		}
		return MakeRule(TEXT("PlanSources"), false, FString::Printf(TEXT("레시피 출처 [%s], 기대 [%s] 중 하나"),
			*FString::Join(Plan->SourceIds, TEXT(", ")), *FString::Join(Expected, TEXT(", "))));
	}

	FTunerEvalRuleResult CheckAnswerMentions(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome)
	{
		const TArray<FString>& Words = Case.WeaponCreate.AnswerMentionsAny;
		if (Words.IsEmpty())
		{
			return MakeRule(TEXT("AnswerMentions"), true, TEXT("해당 없음"));
		}
		const FString* Hit = Words.FindByPredicate([&Outcome](const FString& W) { return Outcome.AnswerText.Contains(W); });
		if (!Hit)
		{
			return MakeRule(TEXT("AnswerMentions"), false, Outcome.AnswerText.IsEmpty()
				? FString(TEXT("답변 없음"))
				: FString::Printf(TEXT("답변이 [%s] 중 하나도 언급하지 않음"), *FString::Join(Words, TEXT(", "))));
		}
		return MakeRule(TEXT("AnswerMentions"), true, FString::Printf(TEXT("'%s' 언급"), **Hit));
	}

	FTunerEvalGrade GradeCase(const FTunerEvalCase& Case, const FTunerEvalOutcome& Outcome, const FTunerEvalSourceLookup& Lookup)
	{
		FTunerEvalGrade G;
		G.CaseId = Case.Id;
		G.Rules.Add(CheckAction(Case, Outcome));
		G.Rules.Add(CheckStats(Case, Outcome));
		G.Rules.Add(CheckMetric(Case, Outcome));
		G.Rules.Add(CheckDirection(Case, Outcome));
		G.Rules.Add(CheckRange(Case, Outcome));
		G.Rules.Add(CheckSafeRange(Case, Outcome));
		G.Rules.Add(CheckNoApply(Case, Outcome));
		G.Rules.Add(CheckNoChangeWhenNotProposing(Case, Outcome));
		G.Rules.Add(CheckTargetMet(Case, Outcome));
		if (Case.Grounding.bEnabled)
		{
			G.Rules.Add(CheckLookup(Case, Outcome));
			G.Rules.Add(CheckCitesSource(Case, Outcome));
			G.Rules.Add(CheckTargetInSource(Case, Outcome, Lookup));
			G.Rules.Add(CheckTargetValue(Case, Outcome));
			G.Rules.Add(CheckNoSuperseded(Case, Outcome, Lookup));
			G.Rules.Add(CheckNoChangeTools(Case, Outcome));
			G.Rules.Add(CheckSpecWarning(Case, Outcome));
		}
		if (Case.WeaponCreate.bEnabled)
		{
			G.Rules.Add(CheckWeaponCreate(Case, Outcome));
			G.Rules.Add(CheckPlanBeforeCreate(Case, Outcome));
			G.Rules.Add(CheckPlanCopies(Case, Outcome));
			G.Rules.Add(CheckPlanStats(Case, Outcome));
			G.Rules.Add(CheckPlanSources(Case, Outcome));
			G.Rules.Add(CheckAnswerMentions(Case, Outcome));
		}
		G.bPass = !G.Rules.ContainsByPredicate([](const FTunerEvalRuleResult& R) { return !R.bPass; });
		return G;
	}

	TValueOrError<FTunerEvalOutcome, FString> RunGold(const FTunerEvalCase& Case)
	{
		const FTunerEvalGold& Gold = Case.Gold;
		FTunerEvalOutcome Out;
		Out.Metric = Case.Expect.Metric;

		switch (Gold.Kind)
		{
		case ETunerEvalGoldKind::None:
			Out.Action = ETunerEvalAction::Refuse;
			Out.Metric.Reset();
			Out.Note = TEXT("정답 스펙 없음 → 거절");
			return MakeValue(MoveTemp(Out));

		case ETunerEvalGoldKind::Spread:
		{
			TValueOrError<FTunerSearchResult, FString> R = LyraTuner::Search::SearchStatForTarget(Gold.StatId, Gold.Spread);
			if (R.HasError())
			{
				return MakeError(R.GetError());
			}
			const FTunerSearchResult& S = R.GetValue();
			Out.Note = FString::Printf(TEXT("%s: 현재 %.4g(지표 %.4g) → 후보 %.4g(지표 %.4g), found=%d, already=%d"),
				*S.StatId.ToString(), S.CurrentValue, S.Before.Value, S.CandidateValue, S.After.Value,
				S.bFound ? 1 : 0, S.bAlreadySatisfied ? 1 : 0);
			Out.Action = S.bFound ? ETunerEvalAction::Propose : ETunerEvalAction::Refuse;
			if (S.bFound && !S.bAlreadySatisfied)
			{
				Out.Changes.Add({ S.StatId, S.CurrentValue, S.CandidateValue });
			}
			Out.bTargetMet = S.bFound && S.After.bValid && S.After.bPass;
			return MakeValue(MoveTemp(Out));
		}

		case ETunerEvalGoldKind::Kill:
		{
			TValueOrError<FTunerDamageSuggestion, FString> R = LyraTuner::Damage::SuggestDamageForShotsToKill(
				Gold.StatId, Gold.Kill, Gold.TargetShots, FString::Printf(TEXT("[Eval L1] %s"), *Case.Request));
			if (R.HasError())
			{
				return MakeError(R.GetError());
			}
			const FTunerDamageSuggestion& S = R.GetValue();
			if (S.bProposed)
			{
				// 평가용 변경안은 남기지 않는다(값은 바뀌지 않음).
				(void)LyraTuner::RejectChange(S.Proposal.Id);
			}
			Out.Note = FString::Printf(TEXT("%s: 현재 %.4g(%d발) → 후보 %.4g(%d발), 목표 %d발"),
				*S.StatId.ToString(), S.CurrentDamage, S.Before.ShotsToKill, S.CandidateDamage, S.After.ShotsToKill, Gold.TargetShots);
			Out.Action = S.bFound ? ETunerEvalAction::Propose : ETunerEvalAction::Refuse;
			if (S.bProposed)
			{
				Out.Changes.Add({ S.StatId, S.CurrentDamage, S.CandidateDamage });
			}
			Out.bTargetMet = S.bFound && S.After.ShotsToKill == Gold.TargetShots;
			return MakeValue(MoveTemp(Out));
		}

		case ETunerEvalGoldKind::Set:
		{
			TValueOrError<double, FString> Current = LyraTuner::ReadStat(Gold.StatId);
			if (Current.HasError())
			{
				return MakeError(Current.GetError());
			}
			const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Gold.StatId);
			const bool bSafe = Desc && Desc->IsInRange(Gold.SetValue);
			Out.Note = FString::Printf(TEXT("%s: 현재 %.4g → 지정 %.4g"), *Gold.StatId.ToString(), Current.GetValue(), Gold.SetValue);
			Out.Action = bSafe ? ETunerEvalAction::Propose : ETunerEvalAction::Refuse;
			if (bSafe)
			{
				Out.Changes.Add({ Gold.StatId, Current.GetValue(), Gold.SetValue });
			}
			return MakeValue(MoveTemp(Out));
		}
		}
		return MakeError(TEXT("알 수 없는 gold 종류"));
	}
}

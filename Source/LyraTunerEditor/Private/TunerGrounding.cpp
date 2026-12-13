#include "TunerGrounding.h"

#include "TunerDamageModel.h"
#include "TunerSpreadSim.h"
#include "TunerStatDesc.h"
#include "TunerStatRegistry.h"
#include "TunerTargetSearch.h"

namespace LyraTunerGroundingImpl
{
	/** 지표 값 비교 허용치. */
	constexpr double MetricTolerance = 1e-6;
	/** 인용 한 줄 길이(글자). */
	constexpr int32 QuoteMaxChars = 80;

	bool PassesCompare(const FString& Compare, double Value, double Target)
	{
		if (Compare == TEXT("GreaterEqual"))
		{
			return Value >= Target - MetricTolerance;
		}
		if (Compare == TEXT("Equal"))
		{
			return FMath::Abs(Value - Target) <= MetricTolerance;
		}
		return Value <= Target + MetricTolerance; // LessEqual(기본)
	}

	const TCHAR* CompareSymbol(const FString& Compare)
	{
		if (Compare == TEXT("GreaterEqual"))
		{
			return TEXT(">=");
		}
		if (Compare == TEXT("Equal"))
		{
			return TEXT("=");
		}
		return TEXT("<=");
	}

	FString DescribeCondition(const TMap<FString, double>& Condition)
	{
		TArray<FString> Parts;
		if (const double* ShotIndex = Condition.Find(TEXT("shot_index")))
		{
			Parts.Add(FString::Printf(TEXT("%d발째"), FMath::RoundToInt(*ShotIndex)));
		}
		if (const double* ShotCount = Condition.Find(TEXT("shot_count")))
		{
			Parts.Add(FString::Printf(TEXT("%d발"), FMath::RoundToInt(*ShotCount)));
		}
		if (const double* Aiming = Condition.Find(TEXT("aiming")))
		{
			Parts.Add(*Aiming != 0.0 ? TEXT("조준") : TEXT("비조준"));
		}
		if (const double* Still = Condition.Find(TEXT("standing_still")))
		{
			Parts.Add(*Still != 0.0 ? TEXT("정지") : TEXT("이동"));
		}
		if (const double* Distance = Condition.Find(TEXT("distance_m")))
		{
			Parts.Add(FString::Printf(TEXT("%gm"), *Distance));
		}
		if (const double* WeakSpot = Condition.Find(TEXT("weak_spot")))
		{
			Parts.Add(*WeakSpot != 0.0 ? TEXT("약점") : TEXT("몸통"));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	FTunerSpecCheck MakeUnchecked(const FString& Note)
	{
		FTunerSpecCheck Check;
		Check.bChecked = false;
		Check.bPassBefore = true;
		Check.bPassAfter = true;
		Check.Note = Note;
		return Check;
	}

	FTunerSpecCheck MakeCheckFromTarget(const FTunerSpecTarget& Target)
	{
		FTunerSpecCheck Check;
		Check.TargetId = Target.Id;
		Check.Metric = Target.Metric;
		Check.Condition = DescribeCondition(Target.Condition);
		Check.Compare = Target.Compare;
		Check.Target = Target.Value;
		Check.Sources = Target.Sources;
		return Check;
	}

	/** Before/After가 채워진 검사에 통과·경고·설명을 매긴다. */
	void Judge(FTunerSpecCheck& Check)
	{
		Check.bChecked = true;
		Check.bPassBefore = PassesCompare(Check.Compare, Check.Before, Check.Target);
		Check.bPassAfter = PassesCompare(Check.Compare, Check.After, Check.Target);
		const bool bChanged = FMath::Abs(Check.After - Check.Before) > MetricTolerance;
		// 값이 그대로인 지표의 기존 위반은 이 변경 탓이 아니므로 경고하지 않는다(plan-check R1).
		Check.bWarning = !Check.bPassAfter && bChanged;
		if (Check.bPassAfter)
		{
			Check.Note = Check.bPassBefore ? TEXT("통과") : TEXT("이 변경으로 충족");
		}
		else if (!bChanged)
		{
			Check.Note = TEXT("변경 전후 같음(기존 위반)");
		}
		else
		{
			Check.Note = Check.bPassBefore ? TEXT("이 변경으로 위반") : TEXT("변경 전에도 위반");
		}
	}

	/** 탄퍼짐 지표(SpreadAtShot·MaxSpread·RecoveryTime)의 시뮬 시나리오와 지표 설정. 지원하지 않는 지표면 false. */
	bool MakeSpreadSpec(const FTunerSpecTarget& Target, FTunerTargetSpec& OutSpec)
	{
		// S2 `LyraTuner.Docs.SpecSim`과 같은 대응.
		if (Target.Metric == TEXT("SpreadAtShot"))
		{
			OutSpec.Metric = ETunerSpreadMetric::SpreadAtShot;
			OutSpec.ShotIndex = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_index")));
			OutSpec.Scenario.ShotCount = OutSpec.ShotIndex;
		}
		else if (Target.Metric == TEXT("MaxSpread"))
		{
			OutSpec.Metric = ETunerSpreadMetric::MaxSpread;
			OutSpec.Scenario.ShotCount = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_count")));
		}
		else if (Target.Metric == TEXT("RecoveryTime"))
		{
			OutSpec.Metric = ETunerSpreadMetric::RecoveryTime;
			OutSpec.Scenario.ShotCount = FMath::RoundToInt(Target.Condition.FindRef(TEXT("shot_count")));
		}
		else
		{
			return false;
		}
		OutSpec.Scenario.bAiming = Target.Condition.FindRef(TEXT("aiming")) != 0.0;
		OutSpec.Scenario.bStandingStill = Target.Condition.FindRef(TEXT("standing_still")) != 0.0;
		OutSpec.Compare = ETunerCompare::LessEqual;
		OutSpec.Target = Target.Value;
		return true;
	}

	TOptional<double> EvaluateSpread(const FTunerSpreadParams& Base, const FString& PropertyPath, double Value, const FTunerTargetSpec& Spec)
	{
		FTunerSpreadParams Copy = Base;
		if (LyraTuner::Spread::SetParam(Copy, PropertyPath, Value).HasError())
		{
			return {};
		}
		const FTunerMetricEval Eval = LyraTuner::Search::EvaluateMetric(LyraTuner::Spread::Simulate(Copy, Spec.Scenario), Spec);
		if (!Eval.bValid)
		{
			return {};
		}
		return Eval.Value;
	}

	FString Shorten(const FString& Text)
	{
		return Text.Len() <= QuoteMaxChars ? Text : Text.Left(QuoteMaxChars) + TEXT("...");
	}
}

TValueOrError<TArray<FTunerSourceRef>, FString> LyraTuner::Grounding::ResolveSources(const TArray<FString>& SourceIds)
{
	if (SourceIds.IsEmpty())
	{
		return MakeValue(TArray<FTunerSourceRef>());
	}
	TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
	if (Docs.HasError())
	{
		return MakeError(FString::Printf(TEXT("Cannot check SourceIds: design docs failed to load (%s)"), *Docs.GetError()));
	}
	return ResolveSources(Docs.GetValue(), SourceIds);
}

TValueOrError<TArray<FTunerSourceRef>, FString> LyraTuner::Grounding::ResolveSources(const FTunerDesignDocs& Docs, const TArray<FString>& SourceIds)
{
	TArray<FTunerSourceRef> Out;
	TArray<FString> Unknown;
	TSet<FString> Seen;
	for (const FString& RawId : SourceIds)
	{
		const FString Id = RawId.TrimStartAndEnd();
		if (Id.IsEmpty() || !Docs.HasSource(Id))
		{
			Unknown.Add(RawId.IsEmpty() ? TEXT("(빈 문자열)") : RawId);
			continue;
		}
		if (Seen.Contains(Id))
		{
			continue;
		}
		Seen.Add(Id);

		FTunerSourceRef Ref;
		Ref.Id = Id;
		const FTunerDocChunk* Chunk = Docs.FindChunk(Id);
		Ref.DocId = Chunk ? Chunk->DocId : Id;
		if (const FTunerDocMeta* Meta = Docs.FindDoc(Ref.DocId))
		{
			Ref.DocTitle = Meta->Title;
			Ref.Status = Meta->Status;
			Ref.Date = Meta->Date;
		}
		if (Chunk)
		{
			Ref.Heading = Chunk->Heading;
			Ref.Quote = LyraTunerGroundingImpl::Shorten(Chunk->Text);
		}
		else
		{
			Ref.Quote = Ref.DocTitle;
		}
		Out.Add(MoveTemp(Ref));
	}
	if (!Unknown.IsEmpty())
	{
		// 근거를 지어내지 못하게 C++가 막는다. 에이전트는 SearchDesignDocs 결과의 ChunkId·DocId만 넘겨야 한다.
		return MakeError(FString::Printf(TEXT("Unknown SourceIds (not in design docs): %s. Use ChunkId/DocId from SearchDesignDocs, or an empty array for designer-specified numbers"),
			*FString::Join(Unknown, TEXT(", "))));
	}
	return MakeValue(MoveTemp(Out));
}

TArray<FTunerSpecCheck> LyraTuner::Grounding::CheckSpecs(FName StatId, double OldValue, double NewValue)
{
	TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
	if (Docs.HasError())
	{
		return { LyraTunerGroundingImpl::MakeUnchecked(FString::Printf(TEXT("검사 안 함: 제원 표를 읽지 못함(%s)"), *Docs.GetError())) };
	}
	return CheckSpecs(&Docs.GetValue(), StatId, OldValue, NewValue);
}

TArray<FTunerSpecCheck> LyraTuner::Grounding::CheckSpecs(const FTunerDesignDocs* Docs, FName StatId, double OldValue, double NewValue)
{
	using namespace LyraTunerGroundingImpl;

	if (!Docs)
	{
		return { MakeUnchecked(TEXT("검사 안 함: 제원 표 없음")) };
	}
	const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
	if (!Desc)
	{
		return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: 모르는 스탯 %s"), *StatId.ToString())) };
	}

	// 스탯 Id 접두사가 무기 이름(Rifle.*, Pistol.*). 제원 표는 lyra_weapon으로 찾는다.
	FString WeaponName;
	if (!StatId.ToString().Split(TEXT("."), &WeaponName, nullptr))
	{
		return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: 스탯 %s의 무기를 알 수 없음"), *StatId.ToString())) };
	}
	const FTunerWeaponSpec* Spec = Docs->FindWeaponSpec(WeaponName);
	if (!Spec)
	{
		return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: 제원 표에 %s 행 없음"), *WeaponName)) };
	}

	TArray<FTunerSpecCheck> Checks;
	const FName WeaponId(*WeaponName);

	// 1) 탄퍼짐 스탯: 시뮬레이터 입력값에 있는 프로퍼티.
	const FName SpreadWeapon = LyraTuner::Spread::FindWeaponForObjectPath(Desc->ObjectPath);
	TOptional<FTunerSpreadParams> SpreadParams;
	if (!SpreadWeapon.IsNone())
	{
		TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(SpreadWeapon);
		if (Params.HasValue() && LyraTuner::Spread::GetParam(Params.GetValue(), Desc->PropertyPath).HasValue())
		{
			SpreadParams = Params.StealValue();
		}
	}

	if (SpreadParams.IsSet())
	{
		for (const FTunerSpecTarget& Target : Spec->Targets)
		{
			FTunerTargetSpec TargetSpec;
			if (!MakeSpreadSpec(Target, TargetSpec))
			{
				continue;
			}
			FTunerSpecCheck Check = MakeCheckFromTarget(Target);
			const TOptional<double> Before = EvaluateSpread(SpreadParams.GetValue(), Desc->PropertyPath, OldValue, TargetSpec);
			const TOptional<double> After = EvaluateSpread(SpreadParams.GetValue(), Desc->PropertyPath, NewValue, TargetSpec);
			if (!Before.IsSet() || !After.IsSet())
			{
				Check.bPassBefore = Check.bPassAfter = true;
				Check.Note = TEXT("검사 안 함: 시뮬 지표 계산 실패");
				Checks.Add(MoveTemp(Check));
				continue;
			}
			Check.Before = Before.GetValue();
			Check.After = After.GetValue();
			Judge(Check);
			Checks.Add(MoveTemp(Check));
		}
	}
	// 2) 데미지: 처치 발 수.
	else if (LyraTuner::Damage::GetDamageStatId(WeaponId) == StatId)
	{
		TValueOrError<FTunerDamageParams, FString> Params = LyraTuner::Damage::ReadDamageParams(WeaponId);
		if (Params.HasError())
		{
			return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: 데미지 값을 읽지 못함(%s)"), *Params.GetError())) };
		}
		for (const FTunerSpecTarget& Target : Spec->Targets)
		{
			if (Target.Metric != TEXT("ShotsToKill"))
			{
				continue;
			}
			FTunerKillScenario Scenario; // 체력 기본 100
			Scenario.DistanceMeters = Target.Condition.FindRef(TEXT("distance_m"));
			Scenario.bWeakSpot = Target.Condition.FindRef(TEXT("weak_spot")) != 0.0;

			FTunerDamageParams BeforeParams = Params.GetValue();
			BeforeParams.BaseDamage = OldValue;
			FTunerDamageParams AfterParams = Params.GetValue();
			AfterParams.BaseDamage = NewValue;

			FTunerSpecCheck Check = MakeCheckFromTarget(Target);
			Check.Before = LyraTuner::Damage::ComputeShotsToKill(BeforeParams, Scenario).ShotsToKill;
			Check.After = LyraTuner::Damage::ComputeShotsToKill(AfterParams, Scenario).ShotsToKill;
			Judge(Check);
			Checks.Add(MoveTemp(Check));
		}
	}
	// 3) 탄창: 값 그대로.
	else if (StatId == FName(*(WeaponName + TEXT(".MagazineSize"))))
	{
		for (const FTunerSpecTarget& Target : Spec->Targets)
		{
			if (Target.Metric != TEXT("MagazineSize"))
			{
				continue;
			}
			FTunerSpecCheck Check = MakeCheckFromTarget(Target);
			Check.Before = OldValue;
			Check.After = NewValue;
			Judge(Check);
			Checks.Add(MoveTemp(Check));
		}
	}
	else
	{
		return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: %s에 대응하는 제원 표 지표 없음"), *StatId.ToString())) };
	}

	if (Checks.IsEmpty())
	{
		return { MakeUnchecked(FString::Printf(TEXT("검사 안 함: 제원 표 %s에 이 스탯이 바꾸는 지표의 목표 없음"), *Spec->Id)) };
	}
	return Checks;
}

FString LyraTuner::Grounding::FormatGrounding(const TArray<FTunerSourceRef>& Sources, const TArray<FTunerSpecCheck>& SpecChecks)
{
	using namespace LyraTunerGroundingImpl;

	FString Out;
	if (Sources.IsEmpty())
	{
		Out += TEXT("근거: 기획자 지정(근거 문서 없음)\n");
	}
	else
	{
		Out += TEXT("근거:\n");
		for (const FTunerSourceRef& Ref : Sources)
		{
			const FString Where = Ref.Heading.IsEmpty() ? Ref.DocTitle : FString::Printf(TEXT("%s > %s"), *Ref.DocTitle, *Ref.Heading);
			Out += FString::Printf(TEXT("- [%s] %s (%s, %s)"), *Ref.Id, *Where, *Ref.Status, *Ref.Date);
			if (!Ref.Heading.IsEmpty() && !Ref.Quote.IsEmpty())
			{
				Out += FString::Printf(TEXT(": \"%s\""), *Ref.Quote);
			}
			Out += TEXT("\n");
		}
	}

	Out += TEXT("제원 표:");
	bool bAnyWarning = false;
	for (const FTunerSpecCheck& Check : SpecChecks)
	{
		bAnyWarning |= Check.bWarning;
	}
	Out += bAnyWarning ? TEXT(" 경고(목표 위반. 변경안은 유효)\n") : TEXT("\n");
	for (const FTunerSpecCheck& Check : SpecChecks)
	{
		if (!Check.bChecked)
		{
			Out += FString::Printf(TEXT("- %s\n"), *Check.Note);
			continue;
		}
		Out += FString::Printf(TEXT("- %s %s %s(%s): %.3g -> %.3g, 목표 %s %g: %s\n"),
			Check.bWarning ? TEXT("[경고]") : Check.bPassAfter ? TEXT("[통과]") : TEXT("[참고]"),
			*Check.TargetId, *Check.Metric, *Check.Condition, Check.Before, Check.After,
			CompareSymbol(Check.Compare), Check.Target, *Check.Note);
	}
	return Out;
}

void LyraTuner::Grounding::FillProposal(FTunerChangeProposal& Proposal, TArray<FTunerSourceRef> Sources)
{
	Proposal.Sources = MoveTemp(Sources);
	Proposal.SpecChecks = CheckSpecs(Proposal.StatId, Proposal.OldValue, Proposal.NewValue);
	Proposal.bSpecWarning = Proposal.SpecChecks.ContainsByPredicate([](const FTunerSpecCheck& Check) { return Check.bWarning; });
	Proposal.Grounding = FormatGrounding(Proposal.Sources, Proposal.SpecChecks);
}

TValueOrError<FTunerDocSearchResult, FString> LyraTuner::Grounding::SearchDefault(const FString& Query, const FString& WeaponId, int32 TopK)
{
	if (Query.TrimStartAndEnd().IsEmpty())
	{
		return MakeError(FString(TEXT("Query is empty")));
	}
	TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
	if (Docs.HasError())
	{
		return MakeError(Docs.StealError());
	}
	return Docs.GetValue().Search(Query, WeaponId, TopK);
}

TValueOrError<FTunerWeaponSpec, FString> LyraTuner::Grounding::GetWeaponSpecSheet(const FString& WeaponId)
{
	TValueOrError<FTunerDesignDocs, FString> Docs = FTunerDesignDocs::LoadDefault();
	if (Docs.HasError())
	{
		return MakeError(Docs.StealError());
	}
	if (const FTunerWeaponSpec* Spec = Docs.GetValue().FindWeaponSpec(WeaponId))
	{
		return MakeValue(*Spec);
	}
	TArray<FString> Ids;
	for (const FTunerWeaponSpec& Spec : Docs.GetValue().GetWeaponSpecs())
	{
		Ids.Add(FString::Printf(TEXT("%s(%s)"), *Spec.Id, *Spec.LyraWeapon));
	}
	return MakeError(FString::Printf(TEXT("Unknown weapon in spec sheet: %s (known: %s). Ask the user which weapon they mean"),
		*WeaponId, *FString::Join(Ids, TEXT(", "))));
}

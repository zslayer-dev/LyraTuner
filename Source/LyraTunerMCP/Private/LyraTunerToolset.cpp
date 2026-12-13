#include "LyraTunerToolset.h"

#include "Kismet/KismetSystemLibrary.h"
#include "TunerApproval.h"
#include "TunerChangeOps.h"
#include "TunerEvalRun.h"
#include "TunerEvalTrace.h"
#include "TunerGrounding.h"
#include "TunerPIEDriver.h"
#include "TunerStatOps.h"
#include "TunerWeaponCreate.h"
#include "TunerWeaponPlan.h"
#include "TunerWeaponValidate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LyraTunerToolset)

namespace
{
	/** 성공이면 값, 실패면 스크립트 오류를 내고 기본값. */
	template <typename T>
	T ValueOrRaise(TValueOrError<T, FString>&& Result)
	{
		if (Result.HasError())
		{
			UKismetSystemLibrary::RaiseScriptError(Result.GetError());
			return T();
		}
		return Result.StealValue();
	}

	/** 평가 추적 중이면 호출을 기록하고(TunerEvalTrace), ValueOrRaise. */
	template <typename T>
	T TracedValueOrRaise(const TCHAR* Tool, const FTunerTraceArgs& Args, TValueOrError<T, FString>&& Result)
	{
		LyraTuner::Eval::Trace::Record(Tool, Args, Result);
		return ValueOrRaise(MoveTemp(Result));
	}

	/** FString을 돌려주는 PIE 툴 기록용. */
	FString TracedString(const TCHAR* Tool, const FTunerTraceArgs& Args, TValueOrError<FString, FString>&& Result)
	{
		return TracedValueOrRaise(Tool, Args, MoveTemp(Result));
	}

	/** 결과 문자열로만 성공을 아는 PIE 툴 기록용. 빈 문자열이면 실패(오류는 이미 스크립트 오류로 냄). */
	FString TraceReturn(const TCHAR* Tool, const FTunerTraceArgs& Args, FString Out)
	{
		if (LyraTuner::Eval::Trace::GetActive())
		{
			LyraTuner::Eval::Trace::RecordCall(Tool, Args, Out.IsEmpty() ? TEXT("실패(스크립트 오류)") : FString(),
				Out.IsEmpty() ? nullptr : LyraTuner::Eval::Trace::Summarize(Out));
		}
		return Out;
	}
}

TArray<FTunerStatValue> ULyraTunerToolset::GetWeaponStats()
{
	return TracedValueOrRaise(TEXT("GetWeaponStats"), FTunerTraceArgs(), LyraTuner::GetAllStats());
}

FTunerChangeProposal ULyraTunerToolset::ProposeChange(FName StatId, double NewValue, const FString& Reason, const TArray<FString>& SourceIds)
{
	return TracedValueOrRaise(TEXT("ProposeChange"),
		FTunerTraceArgs().Add(TEXT("StatId"), StatId).Add(TEXT("NewValue"), NewValue).Add(TEXT("Reason"), Reason).Add(TEXT("SourceIds"), SourceIds),
		LyraTuner::ProposeChange(StatId, NewValue, Reason, SourceIds));
}

FTunerChangeProposal ULyraTunerToolset::ApplyChange(FGuid ProposalId)
{
	// 추적 중이면 기록만 하고 거부(승인 대화상자 없음).
	return ValueOrRaise(LyraTuner::Eval::Trace::ApplyChangeGuarded(ProposalId));
}

FTunerVerifyResult ULyraTunerToolset::VerifyChange(FGuid ProposalId)
{
	return TracedValueOrRaise(TEXT("VerifyChange"), FTunerTraceArgs().Add(TEXT("ProposalId"), ProposalId), LyraTuner::VerifyChange(ProposalId));
}

FTunerChangeProposal ULyraTunerToolset::RevertChange(FGuid ProposalId)
{
	return TracedValueOrRaise(TEXT("RevertChange"), FTunerTraceArgs().Add(TEXT("ProposalId"), ProposalId), LyraTuner::MakeRevertProposal(ProposalId));
}

FTunerSimReport ULyraTunerToolset::SimulateSpread(FName WeaponId, const FTunerFireScenario& Scenario)
{
	return TracedValueOrRaise(TEXT("SimulateSpread"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).AddStruct(TEXT("Scenario"), Scenario),
		LyraTuner::Suggest::SimulateWeapon(WeaponId, Scenario));
}

FTunerSuggestion ULyraTunerToolset::SuggestForTarget(FName StatId, const FTunerTargetSpec& Spec, const FString& Reason, const TArray<FString>& SourceIds)
{
	return TracedValueOrRaise(TEXT("SuggestForTarget"),
		FTunerTraceArgs().Add(TEXT("StatId"), StatId).AddStruct(TEXT("Spec"), Spec).Add(TEXT("Reason"), Reason).Add(TEXT("SourceIds"), SourceIds),
		LyraTuner::Suggest::SuggestForTarget(StatId, Spec, Reason, SourceIds));
}

FTunerRecoilReport ULyraTunerToolset::SimulateRecoil(FName WeaponId, int32 ShotCount, double FireIntervalSecs)
{
	return TracedValueOrRaise(TEXT("SimulateRecoil"),
		FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("ShotCount"), ShotCount).Add(TEXT("FireIntervalSecs"), FireIntervalSecs),
		LyraTuner::Recoil::SimulateWeapon(WeaponId, ShotCount, FireIntervalSecs));
}

FTunerRecoilSuggestion ULyraTunerToolset::SuggestRecoilForTarget(FName StatId, const FTunerRecoilTargetSpec& Spec, const FString& Reason,
	const TArray<FString>& SourceIds)
{
	return TracedValueOrRaise(TEXT("SuggestRecoilForTarget"),
		FTunerTraceArgs().Add(TEXT("StatId"), StatId).AddStruct(TEXT("Spec"), Spec).Add(TEXT("Reason"), Reason).Add(TEXT("SourceIds"), SourceIds),
		LyraTuner::Recoil::SuggestForTarget(StatId, Spec, Reason, SourceIds));
}

FTunerKillReport ULyraTunerToolset::GetShotsToKill(FName WeaponId, const FTunerKillScenario& Scenario)
{
	return TracedValueOrRaise(TEXT("GetShotsToKill"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).AddStruct(TEXT("Scenario"), Scenario),
		LyraTuner::Damage::GetShotsToKill(WeaponId, Scenario));
}

FTunerDamageSuggestion ULyraTunerToolset::SuggestDamageForShotsToKill(FName StatId, const FTunerKillScenario& Scenario, int32 TargetShots, const FString& Reason,
	const TArray<FString>& SourceIds)
{
	return TracedValueOrRaise(TEXT("SuggestDamageForShotsToKill"),
		FTunerTraceArgs().Add(TEXT("StatId"), StatId).AddStruct(TEXT("Scenario"), Scenario).Add(TEXT("TargetShots"), TargetShots).Add(TEXT("Reason"), Reason)
			.Add(TEXT("SourceIds"), SourceIds),
		LyraTuner::Damage::SuggestDamageForShotsToKill(StatId, Scenario, TargetShots, Reason, SourceIds));
}

FTunerDocSearchResult ULyraTunerToolset::SearchDesignDocs(const FString& Query, const FString& WeaponId, int32 TopK)
{
	return TracedValueOrRaise(TEXT("SearchDesignDocs"),
		FTunerTraceArgs().Add(TEXT("Query"), Query).Add(TEXT("WeaponId"), WeaponId).Add(TEXT("TopK"), TopK),
		LyraTuner::Grounding::SearchDefault(Query, WeaponId, TopK));
}

FTunerWeaponSpec ULyraTunerToolset::GetWeaponSpecSheet(const FString& WeaponId)
{
	return TracedValueOrRaise(TEXT("GetWeaponSpecSheet"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId),
		LyraTuner::Grounding::GetWeaponSpecSheet(WeaponId));
}

FTunerSensitivityReport ULyraTunerToolset::AnalyzeSensitivity(FName WeaponId, const FTunerTargetSpec& Spec, double Fraction)
{
	return TracedValueOrRaise(TEXT("AnalyzeSensitivity"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).AddStruct(TEXT("Spec"), Spec).Add(TEXT("Fraction"), Fraction),
		LyraTuner::Sensitivity::AnalyzeWeapon(WeaponId, Spec, Fraction));
}

FString ULyraTunerToolset::StartPIEVerification(FName WeaponId, int32 ShotCount, bool bAim)
{
	const FTunerTraceArgs Args = FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("ShotCount"), ShotCount).Add(TEXT("bAim"), bAim);
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeRunSpec(WeaponId, ShotCount, bAim);
	if (Spec.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Spec.GetError());
		return TraceReturn(TEXT("StartPIEVerification"), Args, FString());
	}
	const FString CsvPath = ValueOrRaise(LyraTuner::PIE::StartSpreadRun(Spec.GetValue()));
	return TraceReturn(TEXT("StartPIEVerification"), Args, CsvPath.IsEmpty() ? FString()
		: FString::Printf(TEXT("PIE 검증 시작: %s %d발 %s. GetPIEVerificationResult로 결과 확인. 기록: %s"),
			*WeaponId.ToString(), ShotCount, bAim ? TEXT("조준") : TEXT("비조준"), *CsvPath));
}

FString ULyraTunerToolset::StartPIEComparison(FName WeaponId, int32 ShotCount, bool bAim, FName DisplayStatId)
{
	const FTunerTraceArgs Args = FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("ShotCount"), ShotCount).Add(TEXT("bAim"), bAim).Add(TEXT("DisplayStatId"), DisplayStatId);
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeComparisonRunSpec(WeaponId, ShotCount, bAim, DisplayStatId);
	if (Spec.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Spec.GetError());
		return TraceReturn(TEXT("StartPIEComparison"), Args, FString());
	}
	const FString CsvPath = ValueOrRaise(LyraTuner::PIE::StartSpreadRun(Spec.GetValue()));
	return TraceReturn(TEXT("StartPIEComparison"), Args, CsvPath.IsEmpty() ? FString()
		: FString::Printf(TEXT("비교 실행 시작: %s %d발 %s ×2연사. 1차 연사 후 대기(bWaitingForContinue) → 변경 승인 → ContinuePIEVerification. 기록: %s"),
			*WeaponId.ToString(), ShotCount, bAim ? TEXT("조준") : TEXT("비조준"), *CsvPath));
}

FString ULyraTunerToolset::StartPIEBurstCheck(FName WeaponId, int32 ShotCount, int32 SwapAfterShot)
{
	const FTunerTraceArgs Args = FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("ShotCount"), ShotCount).Add(TEXT("SwapAfterShot"), SwapAfterShot);
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeBurstRunSpec(WeaponId, ShotCount, SwapAfterShot);
	if (Spec.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Spec.GetError());
		return TraceReturn(TEXT("StartPIEBurstCheck"), Args, FString());
	}
	const FString CsvPath = ValueOrRaise(LyraTuner::PIE::StartSpreadRun(Spec.GetValue()));
	return TraceReturn(TEXT("StartPIEBurstCheck"), Args, CsvPath.IsEmpty() ? FString()
		: FString::Printf(TEXT("점사 확인 시작: %s %d발 연타%s. GetPIEVerificationResult의 BurstCompare로 결과 확인. 기록: %s"),
			*WeaponId.ToString(), ShotCount, SwapAfterShot > 0 ? *FString::Printf(TEXT(", %d발 뒤 교체"), SwapAfterShot) : TEXT(""), *CsvPath));
}

FString ULyraTunerToolset::ContinuePIEVerification()
{
	const FTunerTraceArgs Args = FTunerTraceArgs();
	const TValueOrError<void, FString> Continued = LyraTuner::PIE::ContinueSpreadRun();
	if (Continued.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Continued.GetError());
		return TraceReturn(TEXT("ContinuePIEVerification"), Args, FString());
	}
	return TraceReturn(TEXT("ContinuePIEVerification"), Args, TEXT("2차 연사 시작. GetPIEVerificationResult로 결과 확인"));
}

FString ULyraTunerToolset::StartPIEDelayCheck(FName WeaponId, int32 ShotCount, double DelaySecs)
{
	return TracedString(TEXT("StartPIEDelayCheck"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("ShotCount"), ShotCount).Add(TEXT("DelaySecs"), DelaySecs),
		LyraTuner::PIE::StartDelayCheck(WeaponId, ShotCount, DelaySecs));
}

FString ULyraTunerToolset::StartPIEKillCheck(FName WeaponId, double DistanceMeters, bool bTwoVolleys)
{
	const FTunerTraceArgs Args = FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId).Add(TEXT("DistanceMeters"), DistanceMeters).Add(TEXT("bTwoVolleys"), bTwoVolleys);
	TValueOrError<FTunerPIERunSpec, FString> Spec = LyraTuner::PIE::MakeKillCheckRunSpec(WeaponId, DistanceMeters, bTwoVolleys);
	if (Spec.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Spec.GetError());
		return TraceReturn(TEXT("StartPIEKillCheck"), Args, FString());
	}
	const FString CsvPath = ValueOrRaise(LyraTuner::PIE::StartSpreadRun(Spec.GetValue()));
	return TraceReturn(TEXT("StartPIEKillCheck"), Args, CsvPath.IsEmpty() ? FString()
		: FString::Printf(TEXT("처치 확인 시작: %s 표적 %.1fm%s. GetPIEVerificationResult로 결과 확인. 기록: %s"),
			*WeaponId.ToString(), DistanceMeters, bTwoVolleys ? TEXT(", 2회(1차 후 대기 → 데미지 승인 → ContinuePIEVerification)") : TEXT(""), *CsvPath));
}

FTunerPIEVerifyStatus ULyraTunerToolset::GetPIEVerificationResult()
{
	FTunerPIEVerifyStatus Status = LyraTuner::PIE::GetLastRunStatus();
	LyraTuner::Eval::Trace::RecordCall(TEXT("GetPIEVerificationResult"), FTunerTraceArgs(), FString(), nullptr);
	return Status;
}

FTunerEvalRunSummary ULyraTunerToolset::GradeEvalRun(const FString& RunId, const FString& CaseIdPrefix)
{
	return ValueOrRaise(LyraTuner::Eval::GradeRun(RunId, FString(), CaseIdPrefix));
}

FTunerWeaponPlan ULyraTunerToolset::PlanWeapon(const FTunerWeaponRecipe& Recipe)
{
	return TracedValueOrRaise(TEXT("PlanWeapon"), FTunerTraceArgs().AddStruct(TEXT("Recipe"), Recipe), LyraTuner::Weapon::PlanWeapon(Recipe));
}

FTunerWeaponCreateResult ULyraTunerToolset::CreateWeapon(FGuid PlanId)
{
	// 추적 중이면 기록만 하고 거부(승인 대화상자 없음). 아니면 생성 + 레시피 기준 검증.
	return ValueOrRaise(LyraTuner::Eval::Trace::CreateWeaponGuarded(PlanId));
}

FTunerWeaponValidation ULyraTunerToolset::ValidateWeapon(const FString& WeaponId)
{
	// 단독 검증은 레시피가 없으므로 빈 배열(읽힘·범위만, S4 결정).
	return TracedValueOrRaise(TEXT("ValidateWeapon"), FTunerTraceArgs().Add(TEXT("WeaponId"), WeaponId),
		LyraTuner::Weapon::ValidateWeapon(WeaponId, TArray<FTunerStatOverride>()));
}

#include "TunerDamageModel.h"

#include "TunerChangeOps.h"
#include "TunerGrounding.h"
#include "TunerReflection.h"
#include "TunerSpreadSim.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerDamageModel)

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerDamage, Log, All);

namespace
{
	/** 기획자에게 보여 줄 데미지 단위. */
	constexpr double DamageRoundStep = 0.01;
	/** 표에 항상 넣는 거리(m). 라이플 감쇠 경계 28m 바깥을 보이려고 30m를 넣는다. */
	const double GridDistances[] = { 10.0, 20.0, 30.0 };

	const FName WeakSpotTag(TEXT("Gameplay.Zone.WeakSpot"));

	FTunerDamageParams WithDamage(const FTunerDamageParams& Params, double Damage)
	{
		FTunerDamageParams Copy = Params;
		Copy.BaseDamage = Damage;
		return Copy;
	}

	FString DescribeScenario(const FTunerKillScenario& S)
	{
		return FString::Printf(TEXT("체력 %g, %gm, %s (모두 명중)"), S.TargetHealth, S.DistanceMeters, S.bWeakSpot ? TEXT("약점") : TEXT("몸통"));
	}

	FString ShotsCell(const FTunerKillResult& R)
	{
		return R.ShotsToKill > 0 ? FString::Printf(TEXT("%d발"), R.ShotsToKill) : FString(TEXT("처치 불가"));
	}

	TArray<double> MakeDistances(const FTunerKillScenario& S)
	{
		TArray<double> Distances(GridDistances, UE_ARRAY_COUNT(GridDistances));
		Distances.AddUnique(S.DistanceMeters);
		Distances.Sort();
		return Distances;
	}

	/** 거리·부위별 처치 발 수 표. After가 있으면 변경 전/후를 나란히 놓는다. */
	FString FormatGrid(const FTunerDamageParams& Before, const FTunerDamageParams* After, const FTunerKillScenario& S)
	{
		FString Out = FString::Printf(TEXT("거리·부위별 처치 발 수 (체력 %g)\n\n"), S.TargetHealth);
		Out += After
			? TEXT("| 거리 | 몸통 전 | 몸통 후 | 약점 전 | 약점 후 |\n|---:|---:|---:|---:|---:|\n")
			: TEXT("| 거리 | 몸통 | 약점 |\n|---:|---:|---:|\n");
		for (const double Distance : MakeDistances(S))
		{
			FTunerKillScenario Body = S;
			Body.DistanceMeters = Distance;
			Body.bWeakSpot = false;
			FTunerKillScenario Weak = Body;
			Weak.bWeakSpot = true;

			const FString Row = After
				? FString::Printf(TEXT("| %gm | %s | %s | %s | %s |"), Distance,
					*ShotsCell(LyraTuner::Damage::ComputeShotsToKill(Before, Body)), *ShotsCell(LyraTuner::Damage::ComputeShotsToKill(*After, Body)),
					*ShotsCell(LyraTuner::Damage::ComputeShotsToKill(Before, Weak)), *ShotsCell(LyraTuner::Damage::ComputeShotsToKill(*After, Weak)))
				: FString::Printf(TEXT("| %gm | %s | %s |"), Distance,
					*ShotsCell(LyraTuner::Damage::ComputeShotsToKill(Before, Body)), *ShotsCell(LyraTuner::Damage::ComputeShotsToKill(Before, Weak)));
			// 전제 거리 행은 굵게 표시한다.
			Out += (Distance == S.DistanceMeters ? Row.Replace(TEXT("| "), TEXT("| **")).Replace(TEXT(" |"), TEXT("** |")) : Row) + TEXT("\n");
		}
		return Out;
	}

	FString FormatAssumptions(const FTunerDamageParams& P)
	{
		FString Out = TEXT("\n가정 (PIE 미검증, v0.3에서 확인)\n");
		Out += TEXT("- 체력은 전제 값(Lyra ULyraHealthSet 기본 100). 방어·회복·팀 데미지 없음, 모든 탄 명중\n");
		Out += TEXT("- 한 발 데미지 = BaseDamage × 거리 감쇠(DistanceDamageFalloff, 거리 cm) × 재질 배율 (LyraDamageExecution.cpp:131)\n");
		Out += FString::Printf(TEXT("- 약점 배율 %.2f (MaterialDamageMultiplier의 Gameplay.Zone.WeakSpot), 거리 = 발사 원점 → 명중점\n"), P.WeakSpotMultiplier);
		return Out;
	}

	/** 데미지 스탯 Id → 무기 Id. */
	FName FindWeaponForDamageStat(FName StatId)
	{
		for (const FName WeaponId : LyraTuner::Spread::GetSupportedWeapons())
		{
			if (LyraTuner::Damage::GetDamageStatId(WeaponId) == StatId)
			{
				return WeaponId;
			}
		}
		return NAME_None;
	}
}

FName LyraTuner::Damage::GetDamageStatId(FName WeaponId)
{
	const FName StatId(*FString::Printf(TEXT("%s.Damage"), *WeaponId.ToString()));
	return FTunerStatRegistry::Find(StatId) ? StatId : NAME_None;
}

TValueOrError<FTunerDamageParams, FString> LyraTuner::Damage::ReadDamageParams(FName WeaponId)
{
	const FName StatId = GetDamageStatId(WeaponId);
	const FString InstancePath = LyraTuner::Spread::GetInstanceClassPath(WeaponId);
	if (StatId.IsNone() || InstancePath.IsEmpty())
	{
		return MakeError(FString::Printf(TEXT("No damage model for weapon: %s"), *WeaponId.ToString()));
	}

	TValueOrError<double, FString> Damage = LyraTuner::ReadStat(StatId);
	if (Damage.HasError())
	{
		return MakeError(Damage.StealError());
	}
	TValueOrError<UObject*, FString> Instance = LyraTuner::Reflection::LoadTargetObject(InstancePath);
	if (Instance.HasError())
	{
		return MakeError(Instance.StealError());
	}

	FTunerDamageParams P;
	P.WeaponId = WeaponId;
	P.BaseDamage = Damage.GetValue();
	TValueOrError<void, FString> Curve = LyraTuner::Reflection::ReadCurve(Instance.GetValue(), TEXT("DistanceDamageFalloff"), P.DistanceFalloff);
	if (Curve.HasError())
	{
		return MakeError(Curve.StealError());
	}
	TValueOrError<TOptional<double>, FString> Weak =
		LyraTuner::Reflection::ReadTagMapValue(Instance.GetValue(), TEXT("MaterialDamageMultiplier"), WeakSpotTag);
	if (Weak.HasError())
	{
		return MakeError(Weak.StealError());
	}
	P.WeakSpotMultiplier = Weak.GetValue().Get(1.0);
	return MakeValue(MoveTemp(P));
}

FTunerKillResult LyraTuner::Damage::ComputeShotsToKill(const FTunerDamageParams& P, const FTunerKillScenario& S)
{
	// LyraRangedWeaponInstance::GetDistanceAttenuation(125-129), LyraDamageExecution(126-131)과 같은 float 계산.
	const float DistanceCm = static_cast<float>(S.DistanceMeters * 100.0);
	const float Attenuation = FMath::Max(P.DistanceFalloff.HasAnyData() ? P.DistanceFalloff.Eval(DistanceCm) : 1.0f, 0.0f);
	const float Material = S.bWeakSpot ? static_cast<float>(P.WeakSpotMultiplier) : 1.0f;
	const float Damage = FMath::Max(static_cast<float>(P.BaseDamage) * Attenuation * Material, 0.0f);

	FTunerKillResult R;
	R.DistanceAttenuation = Attenuation;
	R.MaterialMultiplier = Material;
	R.DamagePerShot = Damage;
	if (Damage <= 0.0f)
	{
		return R;
	}

	// LyraHealthSet::PostGameplayEffectExecute(148): Health = Clamp(Health - Damage, 0, MaxHealth), 0 이하면 사망.
	float Health = static_cast<float>(S.TargetHealth);
	int32 Shots = 0;
	while (Health > 0.0f && Shots < 100000)
	{
		Health = FMath::Max(Health - Damage, 0.0f);
		++Shots;
	}
	R.ShotsToKill = Shots;
	return R;
}

TValueOrError<FTunerKillReport, FString> LyraTuner::Damage::GetShotsToKill(FName WeaponId, const FTunerKillScenario& Scenario)
{
	TValueOrError<FTunerDamageParams, FString> Params = ReadDamageParams(WeaponId);
	if (Params.HasError())
	{
		return MakeError(Params.StealError());
	}

	FTunerKillReport Report;
	Report.Params = Params.StealValue();
	Report.Scenario = Scenario;
	Report.Result = ComputeShotsToKill(Report.Params, Scenario);
	Report.Markdown = FString::Printf(TEXT("### %s 처치 발 수\n전제: %s → 한 발 %.2f (데미지 %.2f × 거리 %.2f × 재질 %.2f) → **%s**\n\n"),
		*WeaponId.ToString(), *DescribeScenario(Scenario), Report.Result.DamagePerShot, Report.Params.BaseDamage,
		Report.Result.DistanceAttenuation, Report.Result.MaterialMultiplier, *ShotsCell(Report.Result));
	Report.Markdown += FormatGrid(Report.Params, nullptr, Scenario);
	Report.Markdown += FormatAssumptions(Report.Params);
	UE_LOG(LogLyraTunerDamage, Log, TEXT("GetShotsToKill\n%s"), *Report.Markdown);
	return MakeValue(MoveTemp(Report));
}

TValueOrError<FTunerDamageSuggestion, FString> LyraTuner::Damage::SuggestDamageForShotsToKill(
	FName StatId, const FTunerKillScenario& Scenario, int32 TargetShots, const FString& Reason, const TArray<FString>& SourceIds)
{
	// 없는 출처는 계산 전에 거부한다(이미 충족·도달 불가로 변경안을 만들지 않는 경우에도).
	TValueOrError<TArray<FTunerSourceRef>, FString> Sources = LyraTuner::Grounding::ResolveSources(SourceIds);
	if (Sources.HasError())
	{
		return MakeError(Sources.StealError());
	}

	const FName WeaponId = FindWeaponForDamageStat(StatId);
	const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
	if (WeaponId.IsNone() || !Desc)
	{
		return MakeError(FString::Printf(TEXT("Not a damage stat: %s"), *StatId.ToString()));
	}
	if (TargetShots < 1)
	{
		return MakeError(FString::Printf(TEXT("TargetShots must be >= 1 (got %d)"), TargetShots));
	}
	if (!(Scenario.TargetHealth > 0.0) || Scenario.DistanceMeters < 0.0)
	{
		return MakeError(TEXT("TargetHealth must be > 0 and DistanceMeters >= 0"));
	}

	TValueOrError<FTunerDamageParams, FString> Read = ReadDamageParams(WeaponId);
	if (Read.HasError())
	{
		return MakeError(Read.StealError());
	}
	const FTunerDamageParams& Params = Read.GetValue();

	FTunerDamageSuggestion S;
	S.StatId = StatId;
	S.Scenario = Scenario;
	S.TargetShots = TargetShots;
	S.CurrentDamage = Params.BaseDamage;
	S.Before = ComputeShotsToKill(Params, Scenario);

	auto ShotsWith = [&](double Damage) { return ComputeShotsToKill(WithDamage(Params, Damage), Scenario).ShotsToKill; };
	const double K = S.Before.DistanceAttenuation * S.Before.MaterialMultiplier;

	if (S.Before.ShotsToKill == TargetShots)
	{
		S.bFound = true;
		S.bAlreadySatisfied = true;
		S.CandidateDamage = S.CurrentDamage;
		S.Message = TEXT("현재 데미지가 이미 목표 발 수를 만든다. 바꿀 필요 없음.");
	}
	else if (K <= 0.0)
	{
		S.CandidateDamage = S.CurrentDamage;
		S.Message = TEXT("이 전제에서는 거리 감쇠·재질 배율이 0이라 데미지를 바꿔도 처치할 수 없다.");
	}
	else
	{
		// 정확히 N발 = 데미지가 [H/(N·K), H/((N-1)·K)) 구간. 현재 값에 가까운 쪽 끝을 0.01 단위로 고른다.
		const double H = Scenario.TargetHealth;
		const double Lo = H / (TargetShots * K);
		double Candidate = S.CurrentDamage < Lo
			? FMath::CeilToDouble(Lo / DamageRoundStep - 1.0e-9) * DamageRoundStep
			: FMath::FloorToDouble(H / ((TargetShots - 1) * K) / DamageRoundStep - 1.0e-9) * DamageRoundStep;
		// float 계산 경계에서 한 칸 어긋나면 고친다.
		for (int32 Step = 0; Step < 3 && ShotsWith(Candidate) != TargetShots; ++Step)
		{
			Candidate += (ShotsWith(Candidate) > TargetShots ? DamageRoundStep : -DamageRoundStep);
		}

		const bool bExact = ShotsWith(Candidate) == TargetShots;
		const bool bInRange = Candidate >= Desc->Min - 1.0e-9 && Candidate <= Desc->Max + 1.0e-9;
		if (bExact && bInRange)
		{
			S.bFound = true;
			S.CandidateDamage = Candidate;
			S.Message = FString::Printf(TEXT("데미지 %.2f → %.2f 로 바꾸면 %s에서 %d발 → %d발."),
				S.CurrentDamage, Candidate, *DescribeScenario(Scenario), S.Before.ShotsToKill, TargetShots);
		}
		else
		{
			S.CandidateDamage = FMath::Clamp(Candidate, Desc->Min, Desc->Max);
			S.Message = bExact
				? FString::Printf(TEXT("%d발에는 데미지 %.2f가 필요하지만 안전 범위 [%.2f, %.2f] 밖이다. 범위 끝 %.2f를 참고값으로 보인다."),
					TargetShots, Candidate, Desc->Min, Desc->Max, S.CandidateDamage)
				: FString::Printf(TEXT("0.01 단위로는 정확히 %d발이 되는 데미지를 찾지 못했다."), TargetShots);
		}
	}
	S.After = ComputeShotsToKill(WithDamage(Params, S.CandidateDamage), Scenario);

	const TCHAR* Outcome = S.bAlreadySatisfied ? TEXT("이미 충족") : S.bFound ? TEXT("제안") : TEXT("도달 불가");
	S.Markdown = FString::Printf(TEXT("### %s: %.2f → %.2f (%s)\n전제: %s / 목표: 처치 %d발\n%s\n"),
		*StatId.ToString(), S.CurrentDamage, S.CandidateDamage, Outcome, *DescribeScenario(Scenario), TargetShots, *S.Message);
	if (const FTunerStatDesc* StatDesc = FTunerStatRegistry::Find(StatId))
	{
		S.Markdown += FString::Printf(TEXT("적용 후 조치: %s\n"), *LyraTuner::DescribePostApply(StatDesc->PostApply));
	}
	S.Markdown += TEXT("\n");
	S.Markdown += TEXT("| 지표 | 변경 전 | 변경 후 | 목표 |\n|---|---:|---:|---:|\n");
	S.Markdown += FString::Printf(TEXT("| 처치 발 수 | %s | %s | %d발 |\n"), *ShotsCell(S.Before), *ShotsCell(S.After), TargetShots);
	S.Markdown += FString::Printf(TEXT("| 한 발 데미지 | %.2f | %.2f | |\n\n"), S.Before.DamagePerShot, S.After.DamagePerShot);
	const FTunerDamageParams AfterParams = WithDamage(Params, S.CandidateDamage);
	S.Markdown += FormatGrid(Params, &AfterParams, Scenario);
	S.Markdown += FormatAssumptions(Params);

	if (S.bFound && !S.bAlreadySatisfied)
	{
		const FString Summary = FString::Printf(TEXT("%s 처치 %d발 → %d발 (데미지 %.2f → %.2f, 계산 기준)"),
			*DescribeScenario(Scenario), S.Before.ShotsToKill, S.After.ShotsToKill, S.CurrentDamage, S.CandidateDamage);
		TValueOrError<FTunerChangeProposal, FString> Proposal =
			LyraTuner::ProposeChange(StatId, S.CandidateDamage, Reason.IsEmpty() ? Summary : FString::Printf(TEXT("%s\n%s"), *Reason, *Summary), SourceIds);
		if (Proposal.HasError())
		{
			return MakeError(Proposal.StealError());
		}
		S.Proposal = Proposal.StealValue();
		S.bProposed = true;
		S.Markdown += TEXT("\n") + S.Proposal.Grounding;
	}

	UE_LOG(LogLyraTunerDamage, Log, TEXT("SuggestDamageForShotsToKill\n%s"), *S.Markdown);
	return MakeValue(MoveTemp(S));
}

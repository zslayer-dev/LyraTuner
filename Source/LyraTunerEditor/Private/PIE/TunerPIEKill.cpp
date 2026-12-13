#include "TunerPIEKill.h"

namespace LyraTuner::PIE
{
namespace KillDetail
{
	// Lyra 데미지·체력은 float 계산이라 double 비교에 여유를 둔다.
	constexpr double DamageTolerance = 1.0e-3;
}

FTunerPIEKillVolley EvaluateKillVolley(const TArray<FTunerPIEDamageHit>& Hits, int32 Volley, int32 ShotsFired,
	const FTunerKillResult& Predicted, double AssumedHealth)
{
	using namespace KillDetail;

	FTunerPIEKillVolley Out;
	Out.Volley = Volley;
	Out.ShotsFired = ShotsFired;
	Out.PredictedDamage = Predicted.DamagePerShot;
	Out.PredictedShotsToKill = Predicted.ShotsToKill;
	Out.AssumedHealth = AssumedHealth;

	for (const FTunerPIEDamageHit& Hit : Hits)
	{
		if (Hit.Volley != Volley || Out.bKilled)
		{
			continue; // 처치 이후(시신 명중 등)는 세지 않는다.
		}
		const double Applied = Hit.HealthBefore - Hit.HealthAfter;
		if (Out.HitCount == 0)
		{
			Out.StartHealth = Hit.HealthBefore;
			Out.MeasuredDamage = Applied;
		}
		Out.MaxHealth = Hit.MaxHealth;
		++Out.HitCount;
		// 체력은 0에서 잘리므로 마지막 명중의 기대 감소량은 남은 체력이 상한.
		const double Expected = FMath::Min(Predicted.DamagePerShot, Hit.HealthBefore);
		if (!FMath::IsNearlyEqual(Applied, Expected, DamageTolerance))
		{
			++Out.UnexpectedHits;
		}
		if (Hit.HealthAfter <= 0.0)
		{
			Out.bKilled = true;
			Out.HitsToKill = Out.HitCount;
		}
	}

	TArray<FString> Problems;
	if (Out.HitCount == 0)
	{
		Problems.Add(TEXT("명중 없음"));
	}
	else
	{
		if (!Out.bKilled)
		{
			Problems.Add(FString::Printf(TEXT("처치 못 함(명중 %d)"), Out.HitCount));
		}
		else if (Out.HitsToKill != Predicted.ShotsToKill)
		{
			Problems.Add(FString::Printf(TEXT("처치 명중 수 %d ≠ 예측 %d"), Out.HitsToKill, Predicted.ShotsToKill));
		}
		if (!FMath::IsNearlyEqual(Out.MaxHealth, AssumedHealth, DamageTolerance))
		{
			Problems.Add(FString::Printf(TEXT("최대 체력 %.2f ≠ 전제 %.2f"), Out.MaxHealth, AssumedHealth));
		}
		if (!FMath::IsNearlyEqual(Out.StartHealth, Out.MaxHealth, DamageTolerance))
		{
			Problems.Add(FString::Printf(TEXT("시작 체력 %.2f가 최대 체력 아님"), Out.StartHealth));
		}
		if (Out.UnexpectedHits > 0)
		{
			Problems.Add(FString::Printf(TEXT("예측과 다른 감소량 %d회(약점 명중 등)"), Out.UnexpectedHits));
		}
	}
	Out.bPass = Problems.Num() == 0;
	Out.Verdict = Out.bPass
		? FString::Printf(TEXT("일치: 1회 %.2f, %d명중 처치(예측 %d), 최대 체력 %.0f"), Out.MeasuredDamage, Out.HitsToKill, Predicted.ShotsToKill, Out.MaxHealth)
		: FString::Join(Problems, TEXT(", "));
	return Out;
}

FString FormatKillMarkdown(const TArray<FTunerPIEKillVolley>& Volleys)
{
	FString Md = TEXT("### 처치 실측 vs 예측(GetShotsToKill)\n\n| 연사 | 사격 | 명중 | 최대 체력 | 1회 실측 | 1회 예측 | 처치 명중 | 예측 발 수 | 판정 |\n|---:|---:|---:|---:|---:|---:|---:|---:|---|\n");
	for (const FTunerPIEKillVolley& V : Volleys)
	{
		Md += FString::Printf(TEXT("| %d | %d | %d | %.2f | %.2f | %.2f | %s | %d | %s %s |\n"),
			V.Volley, V.ShotsFired, V.HitCount, V.MaxHealth, V.MeasuredDamage, V.PredictedDamage,
			V.bKilled ? *FString::FromInt(V.HitsToKill) : TEXT("-"), V.PredictedShotsToKill,
			V.bPass ? TEXT("PASS") : TEXT("FAIL"), *V.Verdict);
	}
	return Md;
}
}

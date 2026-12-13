#include "TunerPIEBurstCompare.h"

FTunerPIEBurstReport LyraTuner::PIE::CompareBurst(TConstArrayView<FTunerBurstEvent> Events, const FTunerBurstParams& Params, double SimIntervalSecs,
	double SimCycleSecs, double FrameDeltaSecs, bool bRequireFullBurst)
{
	FTunerPIEBurstReport Report;
	Report.BurstCount = Params.BurstCount;
	Report.BurstCooldownSecs = Params.BurstCooldown;
	Report.SimIntervalSecs = SimIntervalSecs;
	Report.SimCycleSecs = SimCycleSecs;
	Report.FrameDeltaSecs = FrameDeltaSecs;
	// ±1프레임 + 시간 누적 오차
	const double Tolerance = FrameDeltaSecs + 1.0e-4;

	// 기준 시각 = 첫 점사 첫 발
	double T0 = 0.0;
	bool bHasT0 = false;
	for (const FTunerBurstEvent& E : Events)
	{
		if (E.Type == ETunerBurstEventType::Shot && E.ShotInBurst >= 1)
		{
			T0 = E.Time;
			bHasT0 = true;
			break;
		}
	}

	FTunerPIEBurstRow* Row = nullptr;
	double LastShotTime = 0.0;
	for (int32 i = 0; i < Events.Num(); ++i)
	{
		const FTunerBurstEvent& E = Events[i];
		switch (E.Type)
		{
		case ETunerBurstEventType::Shot:
			if (E.ShotInBurst == 1)
			{
				Row = &Report.Bursts.AddDefaulted_GetRef();
				Row->Burst = Report.Bursts.Num();
				Row->Shots = 1;
				Row->FirstShotSecs = E.Time - T0;
			}
			else if (E.ShotInBurst > 1 && Row)
			{
				++Row->Shots;
				Row->MaxIntervalErrorSecs = FMath::Max(Row->MaxIntervalErrorSecs, FMath::Abs((E.Time - LastShotTime) - SimIntervalSecs));
			}
			if (E.ShotInBurst >= 1)
			{
				LastShotTime = E.Time;
			}
			break;
		case ETunerBurstEventType::Block:
			if (Row && Row->Shots == Params.BurstCount)
			{
				Row->bFull = true;
			}
			break;
		case ETunerBurstEventType::Unblock:
		{
			Report.ResidueCount += E.bResidue ? 1 : 0;
			const bool bByReset = Events.IsValidIndex(i + 1) && Events[i + 1].Type == ETunerBurstEventType::Reset
				&& FMath::IsNearlyEqual(Events[i + 1].Time, E.Time);
			if (Row && !bByReset && Row->UnblockSecs < 0.0)
			{
				Row->UnblockSecs = E.Time - T0;
				Row->CycleSecs = Row->UnblockSecs - Row->FirstShotSecs;
			}
			break;
		}
		case ETunerBurstEventType::Reset:
		{
			Report.ResidueCount += E.bResidue ? 1 : 0;
			FTunerPIEBurstReset& Reset = Report.Resets.AddDefaulted_GetRef();
			Reset.TimeSecs = bHasT0 ? E.Time - T0 : E.Time;
			Reset.Reason = E.Reason;
			Reset.bResidue = E.bResidue;
			for (int32 j = i + 1; j < Events.Num(); ++j)
			{
				if (Events[j].Type == ETunerBurstEventType::Shot)
				{
					Reset.bShotAfter = true;
					break;
				}
			}
			Row = nullptr;
			break;
		}
		}
	}

	bool bAllTimed = true;
	for (FTunerPIEBurstRow& R : Report.Bursts)
	{
		if (!R.bFull || R.UnblockSecs < 0.0)
		{
			continue;
		}
		++Report.FullBurstCount;
		R.bPass = R.Shots == Params.BurstCount && R.MaxIntervalErrorSecs <= Tolerance && SimCycleSecs >= 0.0
			&& FMath::Abs(R.CycleSecs - SimCycleSecs) <= Tolerance;
		bAllTimed &= R.bPass;
	}
	Report.bTimingPass = Params.IsEnabled() && (Report.FullBurstCount > 0 || !bRequireFullBurst) && bAllTimed;
	Report.bResetPass = Report.ResidueCount == 0
		&& !Report.Resets.ContainsByPredicate([](const FTunerPIEBurstReset& R) { return !R.bShotAfter; });
	Report.bPass = Report.bTimingPass && Report.bResetPass;

	FString& Md = Report.Markdown;
	Md = FString::Printf(TEXT("### 점사 비교: %s\n\n"), Report.bPass ? TEXT("PASS") : TEXT("MISMATCH"));
	Md += FString::Printf(TEXT("점사 %d발, 쿨다운 %.2fs / 시뮬: 점사 안 간격 %.4fs, 점사 1회 시간 %.4fs / 허용 ±1프레임(%.4fs)\n\n"),
		Params.BurstCount, Params.BurstCooldown, SimIntervalSecs, SimCycleSecs, FrameDeltaSecs);
	Md += TEXT("| 점사 | 발 | 첫 발 | 간격 최대 차 | 해제 | 1회 시간 | 판정 |\n|---:|---:|---:|---:|---:|---:|---|\n");
	for (const FTunerPIEBurstRow& R : Report.Bursts)
	{
		const bool bCompared = R.bFull && R.UnblockSecs >= 0.0;
		Md += FString::Printf(TEXT("| %d | %d | %.4fs | %.4fs | %s | %s | %s |\n"), R.Burst, R.Shots, R.FirstShotSecs, R.MaxIntervalErrorSecs,
			R.UnblockSecs >= 0.0 ? *FString::Printf(TEXT("%.4fs"), R.UnblockSecs) : TEXT("-"),
			R.CycleSecs >= 0.0 ? *FString::Printf(TEXT("%.4fs"), R.CycleSecs) : TEXT("-"),
			bCompared ? (R.bPass ? TEXT("통과") : TEXT("불일치")) : TEXT("비교 안 함(끝까지 못 쏨·초기화)"));
	}
	if (Report.Resets.Num() > 0)
	{
		Md += TEXT("\n| 초기화 | 이유 | 차단 잔류 | 뒤에 사격 |\n|---:|---|---|---|\n");
		for (const FTunerPIEBurstReset& R : Report.Resets)
		{
			Md += FString::Printf(TEXT("| %.4fs | %s | %s | %s |\n"), R.TimeSecs, *R.Reason, R.bResidue ? TEXT("있음") : TEXT("0"),
				R.bShotAfter ? TEXT("있음") : TEXT("없음"));
		}
	}
	Md += FString::Printf(TEXT("\n끝까지 쏜 점사 %d개 시간 %s, 차단 잔류 %d, 초기화 %d개 %s\n"), Report.FullBurstCount,
		Report.FullBurstCount == 0 && !bRequireFullBurst ? TEXT("해당 없음(교체 실행)") : Report.bTimingPass ? TEXT("일치") : TEXT("불일치"), Report.ResidueCount, Report.Resets.Num(),
		Report.bResetPass ? TEXT("모두 다음 사격 가능") : TEXT("문제 있음"));
	return Report;
}

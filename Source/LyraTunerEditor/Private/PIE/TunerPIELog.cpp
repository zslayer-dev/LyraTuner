#include "TunerPIELog.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TunerPIELog)

namespace LyraTuner::PIE
{
	bool IsFireAbility(const FString& AbilityName)
	{
		return AbilityName.Contains(TEXT("Weapon_Fire"));
	}

	bool IsCountedFire(const FTunerPIESpreadLog& Log, const FTunerPIEShot& Shot)
	{
		return Shot.bIsFire && Shot.State.Frame >= Log.FireStartFrame;
	}

	int32 CountFireShots(const FTunerPIESpreadLog& Log)
	{
		int32 Count = 0;
		for (const FTunerPIEShot& Shot : Log.Shots)
		{
			Count += IsCountedFire(Log, Shot) ? 1 : 0;
		}
		return Count;
	}

	FTunerPIESpreadSummary Summarize(const FTunerPIESpreadLog& Log)
	{
		FTunerPIESpreadSummary S;

		double DeltaSum = 0.0;
		for (const FTunerPIEFrame& F : Log.Frames)
		{
			DeltaSum += F.DeltaSecs;
		}
		S.FrameDeltaMean = Log.Frames.Num() > 0 ? DeltaSum / Log.Frames.Num() : 0.0;

		const FTunerPIEShot* FirstFire = nullptr;
		const FTunerPIEShot* LastFire = nullptr;
		double IntervalSum = 0.0;
		for (const FTunerPIEShot& Shot : Log.Shots)
		{
			if (!IsCountedFire(Log, Shot))
			{
				continue;
			}
			++S.FireShotCount;
			S.MaxShotFinalAngle = FMath::Max(S.MaxShotFinalAngle, Shot.State.FinalAngle);
			if (!FirstFire)
			{
				FirstFire = &Shot;
				S.FireMultiplier = Shot.State.Multiplier;
			}
			if (LastFire)
			{
				const double Interval = Shot.State.WorldTime - LastFire->State.WorldTime;
				IntervalSum += Interval;
				S.FireIntervalMin = S.FireShotCount == 2 ? Interval : FMath::Min(S.FireIntervalMin, Interval);
				S.FireIntervalMax = FMath::Max(S.FireIntervalMax, Interval);
			}
			LastFire = &Shot;
		}
		if (S.FireShotCount >= 2)
		{
			S.FireIntervalMean = IntervalSum / (S.FireShotCount - 1);
		}

		// 회복: 마지막 사격 프레임 이후 처음으로 각도가 최소 퍼짐에 닿은 프레임.
		if (LastFire)
		{
			for (const FTunerPIEFrame& F : Log.Frames)
			{
				if (F.Frame >= LastFire->State.Frame && F.WorldTime > LastFire->State.WorldTime
					&& F.Angle <= Log.MinSpreadAngle + 1.0e-4)
				{
					S.RecoveryTimeSecs = F.WorldTime - LastFire->State.WorldTime;
					break;
				}
			}
		}
		return S;
	}

	FTunerPIESpreadLog SliceVolley(const FTunerPIESpreadLog& Log, int32 VolleyIndex)
	{
		if (!Log.VolleyStartFrames.IsValidIndex(VolleyIndex))
		{
			return Log;
		}
		const int64 Begin = Log.VolleyStartFrames[VolleyIndex];
		const int64 End = Log.VolleyStartFrames.IsValidIndex(VolleyIndex + 1) ? Log.VolleyStartFrames[VolleyIndex + 1] : TNumericLimits<int64>::Max();
		auto InRange = [Begin, End](int64 Frame) { return Frame >= Begin && Frame < End; };

		FTunerPIESpreadLog Out;
		Out.MapName = Log.MapName;
		Out.WeaponClass = Log.WeaponClass;
		Out.MinSpreadAngle = Log.MinSpreadAngle;
		Out.Notes = Log.Notes;
		Out.Result = Log.Result;
		Out.FireStartFrame = Begin;
		Out.VolleyStartFrames = { Begin };
		Out.Frames = Log.Frames.FilterByPredicate([&](const FTunerPIEFrame& F) { return InRange(F.Frame); });
		Out.Shots = Log.Shots.FilterByPredicate([&](const FTunerPIEShot& S) { return InRange(S.State.Frame); });
		Out.Impacts = Log.Impacts.FilterByPredicate([&](const FTunerPIEImpact& I) { return InRange(I.Frame); });
		// 서버 사격은 클라보다 몇 프레임 늦지만 다음 연사 시작(대기·자세 수렴 뒤)보다는 앞선다.
		Out.ServerShots = Log.ServerShots.FilterByPredicate([&](const FTunerPIEServerShot& V) { return InRange(V.Frame); });
		return Out;
	}

	double ImpactOffsetDeg(const FVector& CameraLocation, const FVector& CameraForward, const FVector& Point)
	{
		const FVector Dir = (Point - CameraLocation).GetSafeNormal();
		const FVector Fwd = CameraForward.GetSafeNormal();
		if (Dir.IsNearlyZero() || Fwd.IsNearlyZero())
		{
			return -1.0;
		}
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Dir, Fwd), -1.0, 1.0)));
	}

	TArray<FTunerPIEVolleyImpacts> SummarizeImpacts(const FTunerPIESpreadLog& Log)
	{
		TMap<int32, FTunerPIEVolleyImpacts> ByVolley;
		for (const FTunerPIEImpact& I : Log.Impacts)
		{
			if (I.OffsetDeg < 0.0)
			{
				continue;
			}
			FTunerPIEVolleyImpacts& V = ByVolley.FindOrAdd(I.Volley);
			V.Volley = I.Volley;
			V.MeanOffsetDeg += I.OffsetDeg;
			V.MaxOffsetDeg = FMath::Max(V.MaxOffsetDeg, I.OffsetDeg);
			++V.ImpactCount;
		}
		TArray<FTunerPIEVolleyImpacts> Out;
		ByVolley.GenerateValueArray(Out);
		for (FTunerPIEVolleyImpacts& V : Out)
		{
			V.MeanOffsetDeg /= FMath::Max(1, V.ImpactCount);
		}
		Out.Sort([](const FTunerPIEVolleyImpacts& A, const FTunerPIEVolleyImpacts& B) { return A.Volley < B.Volley; });
		return Out;
	}

	FString FormatSummary(const FTunerPIESpreadLog& Log, const FTunerPIESpreadSummary& S)
	{
		return FString::Printf(
			TEXT("%s %s: shots %d, interval mean %.4fs (min %.4f, max %.4f), frame dt %.4fs, mult %.4f, max final %.3f deg, recovery %.4fs, result %s"),
			*Log.MapName, *Log.WeaponClass, S.FireShotCount, S.FireIntervalMean, S.FireIntervalMin, S.FireIntervalMax,
			S.FrameDeltaMean, S.FireMultiplier, S.MaxShotFinalAngle, S.RecoveryTimeSecs, *Log.Result);
	}

	TValueOrError<void, FString> WriteCsv(const FTunerPIESpreadLog& Log, const FString& Path)
	{
		// (프레임, 같은 프레임 안 순서, 줄)로 모은 뒤 정렬한다. 순서: INFO 0 → S 1 → F 2.
		struct FRow { int64 Frame; int32 Order; int32 Seq; FString Text; };
		TArray<FRow> Rows;
		int32 Seq = 0;

		auto FrameCols = [](const FTunerPIEFrame& F)
		{
			const FString Control = F.bHasControl ? FString::Printf(TEXT("%.6f,%.6f"), F.ControlPitch, F.ControlYaw) : FString(TEXT(","));
			return FString::Printf(TEXT("%lld,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%s"),
				F.Frame, F.WorldTime, F.DeltaSecs, F.Heat, F.Angle, F.Multiplier, F.FinalAngle, *Control);
		};
		for (const FTunerPIENote& N : Log.Notes)
		{
			Rows.Add({ N.Frame, 0, Seq++, FString::Printf(TEXT("INFO,%lld,,,,,,,,,%s"), N.Frame, *N.Text.Replace(TEXT(","), TEXT(";"))) });
		}
		for (const FTunerPIEShot& S : Log.Shots)
		{
			Rows.Add({ S.State.Frame, 1, Seq++, FString::Printf(TEXT("S,%s,%s"), *FrameCols(S.State), *S.Ability) });
		}
		for (const FTunerPIEFrame& F : Log.Frames)
		{
			Rows.Add({ F.Frame, 2, Seq++, FString::Printf(TEXT("F,%s,"), *FrameCols(F)) });
		}
		// 탄착: Final 열에 벗어난 각도(도), Note에 "v<연사> x y z".
		for (const FTunerPIEImpact& I : Log.Impacts)
		{
			Rows.Add({ I.Frame, 3, Seq++, FString::Printf(TEXT("H,%lld,,,,,,%.6f,,,v%d %.2f %.2f %.2f"),
				I.Frame, I.OffsetDeg, I.Volley, I.Position.X, I.Position.Y, I.Position.Z) });
		}
		// 표적 체력 감소: Final 열에 감소량, Note에 "v<연사> 이전 이후 최대".
		for (const FTunerPIEDamageHit& D : Log.DamageHits)
		{
			Rows.Add({ D.Frame, 4, Seq++, FString::Printf(TEXT("D,%lld,,,,,,%.6f,,,v%d %.4f %.4f %.4f"),
				D.Frame, D.HealthBefore - D.HealthAfter, D.Volley, D.HealthBefore, D.HealthAfter, D.MaxHealth) });
		}
		// 서버 사격: WorldTime = 서버 시간, Pitch·Yaw = 서버 PC 회전.
		for (const FTunerPIEServerShot& V : Log.ServerShots)
		{
			Rows.Add({ V.Frame, 5, Seq++, FString::Printf(TEXT("V,%lld,%.6f,,,,,,%.6f,%.6f,%s"),
				V.Frame, V.WorldTime, V.ControlPitch, V.ControlYaw, *V.Ability) });
		}
		Rows.StableSort([](const FRow& A, const FRow& B)
		{
			return A.Frame != B.Frame ? A.Frame < B.Frame : A.Order != B.Order ? A.Order < B.Order : A.Seq < B.Seq;
		});

		TArray<FString> Lines;
		Lines.Reserve(Rows.Num() + 3);
		Lines.Add(FString::Printf(TEXT("# %s"), *FormatSummary(Log, Summarize(Log)).Replace(TEXT(","), TEXT(";"))));
		Lines.Add(TEXT("Kind,Frame,WorldTime,Delta,Heat,Angle,Mult,Final,Pitch,Yaw,Note"));
		for (FRow& Row : Rows)
		{
			Lines.Add(MoveTemp(Row.Text));
		}
		Lines.Add(FString::Printf(TEXT("END,%s"), *Log.Result));

		if (!FFileHelper::SaveStringArrayToFile(Lines, *Path))
		{
			return MakeError(FString::Printf(TEXT("CSV 저장 실패: %s"), *Path));
		}
		return MakeValue();
	}
}

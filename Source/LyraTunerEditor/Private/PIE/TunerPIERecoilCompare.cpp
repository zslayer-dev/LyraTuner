#include "TunerPIERecoilCompare.h"

#include "Misc/FileHelper.h"
#include "TunerCombatProfile.h"
#include "TunerRecoilSimInternal.h"

namespace LyraTunerPIERecoilImpl
{
	double AxisDelta(double Value, double Base)
	{
		return FRotator::NormalizeAxis(Value - Base);
	}

	FString FormatParams(const FTunerRecoilParams& P)
	{
		return FString::Printf(TEXT("수직 %.3f° 수평 ±%.3f° 첫 발 ×%.2f 회복 지연 %.3fs 회복 %.1f°/s 시드 %d"),
			P.VerticalKickDeg, P.HorizontalKickDeg, P.FirstShotScale, P.RecoveryDelay, P.RecoveryRateDegPerSec, P.PatternSeed);
	}

	const TCHAR* Mark(bool bPass)
	{
		return bPass ? TEXT("통과") : TEXT("불일치");
	}

	FString FormatMarkdown(const FTunerPIERecoilReport& R)
	{
		FString Out = FString::Printf(TEXT("### 반동 %d차 연사: %s\n\n"), R.Volley, Mark(R.bPass));
		Out += FString::Printf(TEXT("프로필 %s (%s), 허용 %.3f°, 프레임 %.4fs\n\n"), *R.ProfilePath, *R.ParamsText, R.ToleranceDeg, R.FrameDeltaSecs);
		Out += FString::Printf(TEXT("- 발별(킥 직전 누적, 시뮬 = 클라%s): 최대 차 %.4f° -> %s\n"),
			R.bServerCompared ? TEXT(" = 서버") : TEXT(""), R.MaxShotErrorDeg, Mark(R.bShotsPass));
		if (!R.bServerCompared)
		{
			Out += FString::Printf(TEXT("- 서버 비교 안 함: 서버 사격 %d발 / 클라 %d발(개수가 같을 때만 순서로 짝지음)\n"), R.ServerShotCount, R.Rows.Num());
		}
		else if (R.ServerLagShotCount > 0)
		{
			Out += FString::Printf(TEXT("- 서버 %d발은 회복 1프레임 늦은 조준과 일치(회복이 이동 RPC 뒤에 적용됨, 히트스캔은 클라 타깃 데이터라 판정 영향 없음) - 허용\n"),
				R.ServerLagShotCount);
		}
		if (R.bServerCompared && R.ServerSameFrameShotCount > 0)
		{
			Out += FString::Printf(TEXT("- 서버 %d발은 같은 프레임 킥 직후 조준과 일치(서버가 이동 RPC를 사격 RPC보다 먼저 처리한 기록 순서, 판정은 클라 타깃 데이터라 영향 없음) - 허용\n"),
				R.ServerSameFrameShotCount);
		}
		Out += FString::Printf(TEXT("- 프레임 궤적: 최대 차 %.4f° (%d프레임) -> %s\n"), R.MaxTrajectoryErrorDeg, R.Trajectory.Num(), Mark(R.bTrajectoryPass));
		Out += FString::Printf(TEXT("- 첫 발 킥: 시뮬 %.4f° / 실측 %.4f°\n"), R.SimFirstKickDeg, R.MeasuredFirstKickDeg);
		Out += FString::Printf(TEXT("- 회복: 시뮬 %.4fs / 실측 %.4fs, 남은 반동 pitch %.5f° yaw %.5f° -> %s\n\n"),
			R.SimRecoverySecs, R.MeasuredRecoverySecs, R.ResidualPitchDeg, R.ResidualYawDeg, Mark(R.bRecoveryPass));
		Out += TEXT("| 발 | 시각 | 시뮬 pitch | 클라 pitch | 서버 pitch | 시뮬 yaw | 클라 yaw | 서버 yaw | 차 | |\n|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|\n");
		for (const FTunerPIERecoilRow& Row : R.Rows)
		{
			const FString SP = Row.bHasServer ? FString::Printf(TEXT("%.4f°%s"), Row.ServerPitch,
				Row.bServerFrameLag ? TEXT(" (1프레임 늦음)") : Row.bServerSameFrameKick ? TEXT(" (같은 프레임 킥 뒤)") : TEXT(""))
				: FString(TEXT("-"));
			const FString SY = Row.bHasServer ? FString::Printf(TEXT("%+.4f°"), Row.ServerYaw) : FString(TEXT("-"));
			Out += FString::Printf(TEXT("| %d | %.3fs | %.4f° | %.4f° | %s | %+.4f° | %+.4f° | %s | %.4f° | %s |\n"),
				Row.ShotIndex, Row.TimeSecs, Row.SimPitch, Row.ClientPitch, *SP, Row.SimYaw, Row.ClientYaw, *SY, Row.ErrorDeg, Mark(Row.bPass));
		}
		return Out;
	}
}

namespace LyraTuner::PIE
{
	TValueOrError<FTunerPIERecoilReport, FString> CompareRecoil(const FTunerPIESpreadLog& Volley, const FTunerRecoilParams& Params,
		const FString& ProfilePath, int32 VolleyNumber, double ToleranceDeg)
	{
		using namespace LyraTunerPIERecoilImpl;

		const TArray<FTunerPIEShot> Shots = Volley.Shots.FilterByPredicate([&Volley](const FTunerPIEShot& S) { return IsCountedFire(Volley, S); });
		if (Shots.IsEmpty())
		{
			return MakeError(TEXT("반동 비교: 사격 기록 없음"));
		}
		if (Shots.ContainsByPredicate([](const FTunerPIEShot& S) { return !S.State.bHasControl; }))
		{
			return MakeError(TEXT("반동 비교: 사격 기록에 컨트롤 회전 없음(PC를 못 읽음)"));
		}
		const int64 FirstShotFrame = Shots[0].State.Frame;
		const TArray<FTunerPIEFrame> Frames = Volley.Frames.FilterByPredicate(
			[FirstShotFrame](const FTunerPIEFrame& F) { return F.Frame >= FirstShotFrame && F.bHasControl; });
		if (Frames.IsEmpty())
		{
			return MakeError(TEXT("반동 비교: 첫 발 이후 컨트롤 회전 프레임 기록 없음"));
		}

		double DtSum = 0.0;
		int32 DtCount = 0;
		for (const FTunerPIEFrame& F : Frames)
		{
			if (F.DeltaSecs > 0.0)
			{
				DtSum += F.DeltaSecs;
				++DtCount;
			}
		}
		const double Dt = DtCount > 0 ? DtSum / DtCount : 1.0 / 60.0;
		const double T0 = Shots[0].State.WorldTime;
		auto ToTick = [Dt, T0](double WorldTime) { return FMath::RoundToInt64((WorldTime - T0) / Dt); };

		TArray<double> ShotTimes;
		for (const FTunerPIEShot& S : Shots)
		{
			ShotTimes.Add(static_cast<double>(ToTick(S.State.WorldTime)) * Dt);
		}
		TArray<FVector2D> TickAccum;
		const FTunerRecoilSimResult Sim = LyraTuner::RecoilInternal::Simulate(Params, ShotTimes, Dt, &TickAccum);

		FTunerPIERecoilReport R;
		R.Volley = VolleyNumber;
		R.ProfilePath = ProfilePath;
		R.ParamsText = FormatParams(Params);
		R.ToleranceDeg = ToleranceDeg;
		R.FrameDeltaSecs = Dt;
		R.SimRecoverySecs = Sim.RecoveryTimeSecs;

		// 기준: 첫 발 킥 전 클라 조준. 서버 n발째는 같은 기준에서 뺀다(서버 조준 = 클라 킥 전 조준이어야 함).
		const double BasePitch = Shots[0].State.ControlPitch;
		const double BaseYaw = Shots[0].State.ControlYaw;
		// 서버 사격도 연사 시작 이후만 센다. 개수가 같을 때만 순서로 짝지어 비교한다(다르면 짝을 확신할 수 없음).
		const int64 FireStart = Volley.FireStartFrame;
		const TArray<FTunerPIEServerShot> Server = Volley.ServerShots.FilterByPredicate(
			[FireStart](const FTunerPIEServerShot& V) { return V.Frame >= FireStart; });
		R.ServerShotCount = Server.Num();
		R.bServerCompared = Server.Num() == Shots.Num();

		R.bShotsPass = Sim.Shots.Num() == Shots.Num();
		for (int32 i = 0; i < Shots.Num() && i < Sim.Shots.Num(); ++i)
		{
			FTunerPIERecoilRow& Row = R.Rows.AddDefaulted_GetRef();
			Row.ShotIndex = i + 1;
			Row.TimeSecs = ShotTimes[i];
			Row.SimPitch = Sim.Shots[i].PreAccumPitch;
			Row.SimYaw = Sim.Shots[i].PreAccumYaw;
			Row.ClientPitch = AxisDelta(Shots[i].State.ControlPitch, BasePitch);
			Row.ClientYaw = AxisDelta(Shots[i].State.ControlYaw, BaseYaw);
			Row.ErrorDeg = FMath::Max(FMath::Abs(Row.ClientPitch - Row.SimPitch), FMath::Abs(Row.ClientYaw - Row.SimYaw));
			if (R.bServerCompared)
			{
				Row.bHasServer = true;
				Row.ServerPitch = AxisDelta(Server[i].ControlPitch, BasePitch);
				Row.ServerYaw = AxisDelta(Server[i].ControlYaw, BaseYaw);
				const double ServerErr = FMath::Max(FMath::Abs(Row.ServerPitch - Row.SimPitch), FMath::Abs(Row.ServerYaw - Row.SimYaw));
				// 회복 중에 쏜 발은 서버가 회복 1프레임 늦은 조준(발사 2틱 전 끝 누적)을 가질 수 있다(행 주석). 그 값도 허용한다.
				// 단 직전 발이 그 틱보다 뒤(간격 1틱)면 2틱 전 끝 누적은 직전 킥 전 값이라 "한 발 통째로 늦음"까지 통과하므로 허용하지 않는다.
				const int64 LagTick = ToTick(Shots[i].State.WorldTime) - 2;
				const bool bPrevShotBeforeLag = i == 0 || ToTick(Shots[i - 1].State.WorldTime) <= LagTick;
				double LagErr = TNumericLimits<double>::Max();
				if (bPrevShotBeforeLag && TickAccum.IsValidIndex(LagTick))
				{
					LagErr = FMath::Max(FMath::Abs(Row.ServerPitch - TickAccum[LagTick].X), FMath::Abs(Row.ServerYaw - TickAccum[LagTick].Y));
				}
				Row.bServerFrameLag = ServerErr > ToleranceDeg && LagErr <= ToleranceDeg;
				R.ServerLagShotCount += Row.bServerFrameLag ? 1 : 0;
				// 서버가 같은 프레임 이동 RPC를 사격 RPC보다 먼저 처리하면 이 발의 킥 직후 조준(발 틱 끝 누적)을 가진다.
				// 다음 발이 바로 다음 틱이면 그 값은 다음 발 킥 전 값과 같아 "한 발 통째로 이름"과 구별할 수 없으므로 허용하지 않는다.
				const int64 ShotTick = ToTick(Shots[i].State.WorldTime);
				const bool bNextShotLater = i + 1 >= Shots.Num() || ToTick(Shots[i + 1].State.WorldTime) > ShotTick + 1;
				double SameFrameErr = TNumericLimits<double>::Max();
				if (bNextShotLater && TickAccum.IsValidIndex(ShotTick))
				{
					SameFrameErr = FMath::Max(FMath::Abs(Row.ServerPitch - TickAccum[ShotTick].X), FMath::Abs(Row.ServerYaw - TickAccum[ShotTick].Y));
				}
				Row.bServerSameFrameKick = ServerErr > ToleranceDeg && !Row.bServerFrameLag && SameFrameErr <= ToleranceDeg;
				R.ServerSameFrameShotCount += Row.bServerSameFrameKick ? 1 : 0;
				Row.ErrorDeg = FMath::Max(Row.ErrorDeg, FMath::Min3(ServerErr, LagErr, SameFrameErr));
			}
			Row.bPass = Row.ErrorDeg <= ToleranceDeg;
			R.bShotsPass &= Row.bPass;
			R.MaxShotErrorDeg = FMath::Max(R.MaxShotErrorDeg, Row.ErrorDeg);
		}
		if (R.Rows.Num() >= 2)
		{
			R.SimFirstKickDeg = R.Rows[1].SimPitch;
			R.MeasuredFirstKickDeg = R.Rows[1].ClientPitch;
		}

		// 프레임 끝 궤적(같은 프레임 킥·회복 뒤 = 시뮬 그 틱 끝).
		R.bTrajectoryPass = true;
		const int64 LastShotFrame = Shots.Last().State.Frame;
		const double LastShotTime = ShotTimes.Last();
		for (const FTunerPIEFrame& F : Frames)
		{
			const int64 Tick = ToTick(F.WorldTime);
			const FVector2D SimAccum = TickAccum.IsValidIndex(Tick) ? TickAccum[Tick] : FVector2D::ZeroVector;
			FTunerPIERecoilTick& T = R.Trajectory.AddDefaulted_GetRef();
			T.TimeSecs = static_cast<double>(Tick) * Dt;
			T.SimPitch = SimAccum.X;
			T.SimYaw = SimAccum.Y;
			T.PiePitch = AxisDelta(F.ControlPitch, BasePitch);
			T.PieYaw = AxisDelta(F.ControlYaw, BaseYaw);
			const double Err = FMath::Max(FMath::Abs(T.PiePitch - T.SimPitch), FMath::Abs(T.PieYaw - T.SimYaw));
			R.MaxTrajectoryErrorDeg = FMath::Max(R.MaxTrajectoryErrorDeg, Err);
			R.bTrajectoryPass &= Err <= ToleranceDeg;

			if (R.MeasuredRecoverySecs < 0.0 && F.Frame > LastShotFrame
				&& FMath::Abs(T.PiePitch) <= RecoilReturnedDeg && FMath::Abs(T.PieYaw) <= RecoilReturnedDeg)
			{
				R.MeasuredRecoverySecs = T.TimeSecs - LastShotTime;
			}
		}
		R.ResidualPitchDeg = R.Trajectory.Last().PiePitch;
		R.ResidualYawDeg = R.Trajectory.Last().PieYaw;
		R.bRecoveryPass = R.SimRecoverySecs >= 0.0 && R.MeasuredRecoverySecs >= 0.0
			&& FMath::Abs(R.SimRecoverySecs - R.MeasuredRecoverySecs) <= Dt * 1.01
			&& FMath::Abs(R.ResidualPitchDeg) <= ToleranceDeg && FMath::Abs(R.ResidualYawDeg) <= ToleranceDeg;
		R.bPass = R.bShotsPass && R.bTrajectoryPass && R.bRecoveryPass;
		R.Markdown = FormatMarkdown(R);
		return MakeValue(MoveTemp(R));
	}

	TValueOrError<TPair<FTunerRecoilParams, FString>, FString> LoadRecoilParamsForClass(const FString& InstanceClassPath)
	{
		TValueOrError<const UTunerCombatProfile*, FString> Profile = LyraTuner::RecoilInternal::FindProfileForClassPath(InstanceClassPath);
		if (Profile.HasError())
		{
			return MakeError(Profile.StealError());
		}
		const FTunerRecoilParams Params = Profile.GetValue()->ToRecoilParams();
		FString Error;
		if (!FTunerRecoilModel::Validate(Params, Error))
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), *Profile.GetValue()->GetPathName(), *Error));
		}
		return MakeValue(TPair<FTunerRecoilParams, FString>(Params, Profile.GetValue()->GetPathName()));
	}

	TArray<FVector2D> PredictPreShotOffsets(const FTunerRecoilParams& Params, int32 ShotCount, double ShotIntervalSecs, double TickDeltaSecs)
	{
		const double Dt = TickDeltaSecs > 0.0 ? TickDeltaSecs : 1.0 / 60.0;
		const int32 TicksPerShot = FMath::Max(1, FMath::RoundToInt32(ShotIntervalSecs / Dt));
		const FTunerRecoilSimResult Sim = LyraTuner::RecoilInternal::Simulate(Params,
			LyraTuner::RecoilInternal::MakeShotTimes(ShotCount, TicksPerShot, Dt), Dt);
		TArray<FVector2D> Out;
		for (const FTunerRecoilShot& Shot : Sim.Shots)
		{
			Out.Emplace(Shot.PreAccumPitch, Shot.PreAccumYaw);
		}
		return Out;
	}

	TValueOrError<void, FString> WriteRecoilCsvs(TConstArrayView<FTunerPIERecoilReport> Reports, const FString& BasePathWithoutExt)
	{
		TArray<FString> Comment;
		for (const FTunerPIERecoilReport& R : Reports)
		{
			Comment.Add(FString::Printf(TEXT("v%d %s %s %s 서버 1프레임 늦음 %d발 같은 프레임 킥 뒤 %d발(ErrorDeg는 허용 값 중 가까운 쪽 기준)"), R.Volley, *R.ProfilePath, *R.ParamsText,
				R.bPass ? TEXT("PASS") : TEXT("MISMATCH"), R.ServerLagShotCount, R.ServerSameFrameShotCount));
		}
		const FString Header = FString::Printf(TEXT("# %s"), *FString::Join(Comment, TEXT(" | ")).Replace(TEXT(","), TEXT(";")));

		TArray<FString> ShotLines = { Header, TEXT("Volley,Shot,Time,SimPitch,SimYaw,ClientPitch,ClientYaw,ServerPitch,ServerYaw,ErrorDeg,Pass") };
		TArray<FString> TrajLines = { Header, TEXT("Volley,Time,SimPitch,SimYaw,PiePitch,PieYaw") };
		for (const FTunerPIERecoilReport& R : Reports)
		{
			for (const FTunerPIERecoilRow& Row : R.Rows)
			{
				const FString ServerCols = Row.bHasServer ? FString::Printf(TEXT("%.6f,%.6f"), Row.ServerPitch, Row.ServerYaw) : FString(TEXT(","));
				ShotLines.Add(FString::Printf(TEXT("%d,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%s,%.6f,%d"), R.Volley, Row.ShotIndex, Row.TimeSecs,
					Row.SimPitch, Row.SimYaw, Row.ClientPitch, Row.ClientYaw, *ServerCols, Row.ErrorDeg, Row.bPass ? 1 : 0));
			}
			for (const FTunerPIERecoilTick& T : R.Trajectory)
			{
				TrajLines.Add(FString::Printf(TEXT("%d,%.6f,%.6f,%.6f,%.6f,%.6f"), R.Volley, T.TimeSecs, T.SimPitch, T.SimYaw, T.PiePitch, T.PieYaw));
			}
		}
		const FString ShotsPath = BasePathWithoutExt + TEXT("_recoil_shots.csv");
		const FString TrajPath = BasePathWithoutExt + TEXT("_recoil_traj.csv");
		// 주석에 한글이 있어 기본(자동)이면 UTF-16이 된다 -> 그래프 스크립트가 읽기 쉽게 UTF-8로.
		constexpr FFileHelper::EEncodingOptions Utf8 = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
		if (!FFileHelper::SaveStringArrayToFile(ShotLines, *ShotsPath, Utf8) || !FFileHelper::SaveStringArrayToFile(TrajLines, *TrajPath, Utf8))
		{
			return MakeError(FString::Printf(TEXT("반동 CSV 저장 실패: %s"), *BasePathWithoutExt));
		}
		return MakeValue();
	}
}

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerPIELog.h"
#include "TunerPIERecoil.h"
#include "TunerRecoilModel.h"

/** v0.7 S4 반동 비교(Runtime 타입을 쓰므로 Private). 자동화 테스트가 PIE 없이 부른다. */
namespace LyraTuner::PIE
{
	/** 발별·궤적 허용 오차(도). PROGRESS S4 끝나는 조건. */
	inline constexpr double RecoilToleranceDeg = 0.01;
	/** 회복으로 "돌아왔다"고 보는 남은 반동(도). */
	inline constexpr double RecoilReturnedDeg = 1.0e-4;

	/**
	 * 연사 하나(SliceVolley 결과)를 반동 시뮬과 비교한다. 기준 = 첫 사격 활성화 때 클라 컨트롤 회전(연사 시작 전 회복이 끝났다고 봄).
	 * 사격 시각은 실측 WorldTime을 프레임 dt(기록 평균)로 틱에 맞춰 재생한다.
	 * 서버 사격은 FireStartFrame 이후만 세고, 클라 발 수와 같을 때만 순서로 짝지어 비교한다.
	 * 오류: 사격 기록 없음, 컨트롤 회전 기록 없음, 프레임 기록 없음.
	 */
	TValueOrError<FTunerPIERecoilReport, FString> CompareRecoil(const FTunerPIESpreadLog& Volley, const FTunerRecoilParams& Params,
		const FString& ProfilePath, int32 VolleyNumber, double ToleranceDeg = RecoilToleranceDeg);

	/** 무기 인스턴스 클래스 경로의 프로필 값과 경로(에셋 읽기만). 프로필이 없으면 오류(반동 비교 안 함). */
	TValueOrError<TPair<FTunerRecoilParams, FString>, FString> LoadRecoilParamsForClass(const FString& InstanceClassPath);

	/**
	 * 고정 간격 사격의 킥 직전 누적 반동 예측(X = pitch, Y = yaw). 벽에 예측 조준 궤적을 그릴 때 쓴다.
	 * ShotIntervalSecs는 틱 경계 값으로 맞춘다.
	 */
	TArray<FVector2D> PredictPreShotOffsets(const FTunerRecoilParams& Params, int32 ShotCount, double ShotIntervalSecs, double TickDeltaSecs);

	/**
	 * 반동 비교 CSV 두 개를 쓴다(겹침 그래프·골든 테스트 입력).
	 * <Base>_recoil_shots.csv: Volley,Shot,Time,SimPitch,SimYaw,ClientPitch,ClientYaw,ServerPitch,ServerYaw,ErrorDeg,Pass
	 * <Base>_recoil_traj.csv: Volley,Time,SimPitch,SimYaw,PiePitch,PieYaw
	 * 첫 줄은 "#" 주석(연사별 프로필 값).
	 */
	TValueOrError<void, FString> WriteRecoilCsvs(TConstArrayView<FTunerPIERecoilReport> Reports, const FString& BasePathWithoutExt);
}

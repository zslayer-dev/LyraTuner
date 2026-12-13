#pragma once

#include "CoreMinimal.h"
#include "TunerBurstGate.h"
#include "TunerRecoilModel.h"
#include "TunerRecoilSim.h"

class UTunerCombatProfile;

/** 반동 시뮬레이터의 순수 함수(Runtime 타입을 쓰므로 Private). 자동화 테스트가 에셋 없이 부른다. */
namespace LyraTuner::RecoilInternal
{
	/** 시뮬레이션 시작 월드 시간(초). FTunerRecoilState::LastShotTime 음수 = 아직 안 쏨과 겹치지 않게 양수. */
	inline constexpr double StartWorldTimeSecs = 10.0;
	/** 마지막 발 이후 회복을 더 돌려 볼 시간(초). 누적 11°를 5°/s로 회복해도 충분. */
	inline constexpr double PostFireSimSecs = 10.0;
	/** 발 수 상한. */
	inline constexpr int32 MaxShotCount = 200;

	/** 프로필 프로퍼티 이름(StatDesc.PropertyPath)에 해당하는 반동 파라미터를 읽는다. */
	TValueOrError<double, FString> GetParam(const FTunerRecoilParams& Params, const FString& PropertyPath);

	/** 파라미터 사본을 바꾼다(탐색용). */
	TValueOrError<void, FString> SetParam(FTunerRecoilParams& Params, const FString& PropertyPath, double Value);

	/**
	 * 틱 단위 반동 시뮬레이션. ShotTimesSecs는 첫 발 기준 시각(틱 경계 값, 오름차순).
	 * 한 틱 안에서는 발사(킥) 뒤 회복(subsystem 틱) 순서. 순수 계산.
	 * OutTickAccum이 있으면 틱마다 끝(킥·회복 뒤) 누적 반동(X = pitch, Y = yaw)을 담는다(PIE 프레임 끝 궤적 비교용).
	 * 다 회복되면 멈추므로 그 뒤 틱은 0으로 보면 된다.
	 */
	FTunerRecoilSimResult Simulate(const FTunerRecoilParams& Params, TConstArrayView<double> ShotTimesSecs, double TickDeltaSecs,
		TArray<FVector2D>* OutTickAccum = nullptr);

	/** 무기 인스턴스 클래스 경로를 가리키는 /LyraTuner/ 프로필 하나(에셋 읽기만). 없거나 둘 이상이면 오류. */
	TValueOrError<const UTunerCombatProfile*, FString> FindProfileForClassPath(const FString& InstanceClassPath);

	/** ShotCount발을 TicksPerShot틱 간격으로 쏘는 시각(테스트·고정 간격용). */
	TArray<double> MakeShotTimes(int32 ShotCount, int32 TicksPerShot, double TickDeltaSecs);

	/** 프로필 목록에서 클래스 경로를 가리키는 프로필 하나를 고른다. 없거나 둘 이상이면 오류. */
	TValueOrError<const UTunerCombatProfile*, FString> SelectProfileForClass(TConstArrayView<const UTunerCombatProfile*> Profiles,
		const FString& InstanceClassPath);

	/** 시뮬레이터가 다루는 프로필 값 전체(반동 + 점사, v0.7 S5). */
	struct FCombatSimParams
	{
		FTunerRecoilParams Recoil;
		FTunerBurstParams Burst;
	};

	/** 반동·점사 프로퍼티 이름(StatDesc.PropertyPath)으로 값을 읽고 쓴다. BurstCount는 정수(쓰기 때 반올림). */
	TValueOrError<double, FString> GetCombatParam(const FCombatSimParams& Params, const FString& PropertyPath);
	TValueOrError<void, FString> SetCombatParam(FCombatSimParams& Params, const FString& PropertyPath, double Value);

	/**
	 * 반동 + 점사 시뮬레이션. 점사 끔이면 BaseShotTimesSecs(무기 기본 발사 시각)를 그대로 쓰고,
	 * 켜져 있으면 TunerMakeBurstSchedule(탭 가정)로 발사 시각을 만든 뒤 반동을 돌린다. 점사 지표도 채운다.
	 * BaseShotTimesSecs는 2발 이상이어야 점사 안 간격을 안다(1발이면 1틱 간격으로 본다).
	 */
	FTunerRecoilSimResult SimulateCombat(const FCombatSimParams& Params, TConstArrayView<double> BaseShotTimesSecs, int32 ShotCount,
		double TickDeltaSecs, TArray<FVector2D>* OutTickAccum = nullptr);

	/**
	 * 반동·점사 한 필드를 [Min, Max]에서 바꿔 목표를 맞춘다. BurstCount는 정수를 모두 훑어
	 * 통과 값 중 현재 값에 가장 가까운 것(없으면 목표에 가장 가까운 값), 나머지는 공용 격자·이분 탐색.
	 */
	TValueOrError<FTunerRecoilSearchResult, FString> SearchCombatParam(const FCombatSimParams& Params, TConstArrayView<double> BaseShotTimesSecs,
		double TickDeltaSecs, const FString& PropertyPath, double Min, double Max, const FTunerRecoilTargetSpec& Spec);

	/** 파라미터 사본의 한 필드를 [Min, Max]에서 바꿔 목표를 맞춘다(공용 격자·이분 탐색). */
	TValueOrError<FTunerRecoilSearchResult, FString> SearchParam(const FTunerRecoilParams& Params, TConstArrayView<double> ShotTimesSecs,
		double TickDeltaSecs, const FString& PropertyPath, double Min, double Max, const FTunerRecoilTargetSpec& Spec);
}

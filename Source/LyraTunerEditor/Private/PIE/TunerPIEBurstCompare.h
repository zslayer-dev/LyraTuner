#pragma once

#include "CoreMinimal.h"
#include "TunerBurstGate.h"
#include "TunerCombatSubsystem.h"
#include "TunerPIERecoil.h"

/** v0.7 S5 점사 비교(Runtime 타입을 쓰므로 Private). 자동화 테스트가 PIE 없이 부른다. */
namespace LyraTuner::PIE
{
	/**
	 * 클라 subsystem 점사 기록(UTunerCombatSubsystem::GetBurstEvents)을 점사 시뮬과 비교한다.
	 * - 점사 = 점사 안 발 번호 1부터 이어지는 Shot 기록. 끝까지 쏘고(발 수 = BurstCount, Block) 해제까지 본 점사만 시간을 비교한다.
	 * - 발 수 일치, 점사 안 간격 = SimIntervalSecs, 첫 발 ~ 해제 = SimCycleSecs(모두 ±1프레임).
	 * - 초기화(Reset)마다 차단 잔류 없음 + 그 뒤 사격(커밋)이 있어야 통과(다음 사격 가능).
	 * Reset 직전 같은 시각의 Unblock은 초기화가 푼 것이라 점사 해제로 세지 않는다.
	 * bRequireFullBurst가 false면(점사 중 교체 실행) 끝까지 쏜 점사가 없어도 시간 비교를 "해당 없음"으로 통과시킨다.
	 */
	FTunerPIEBurstReport CompareBurst(TConstArrayView<FTunerBurstEvent> Events, const FTunerBurstParams& Params, double SimIntervalSecs,
		double SimCycleSecs, double FrameDeltaSecs, bool bRequireFullBurst = true);
}

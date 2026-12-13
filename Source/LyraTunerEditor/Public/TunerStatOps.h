#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

struct FTunerStatDesc;
struct FTunerStatValue;
enum class ETunerPostApplyAction : uint8;

/** 레지스트리와 접근기를 묶은 스탯 단위 연산. MCP 래퍼와 변경안 처리가 이 함수들을 쓴다. */
namespace LyraTuner
{
	/** StatId로 스탯을 찾아 해당 접근기로 현재 값을 읽는다. */
	LYRATUNEREDITOR_API TValueOrError<double, FString> ReadStat(FName StatId);

	/** 등록된 모든 스탯의 설명과 현재 값. 하나라도 읽지 못하면 실패. */
	LYRATUNEREDITOR_API TValueOrError<TArray<FTunerStatValue>, FString> GetAllStats();

	/** 값이 유한하고 Desc의 안전 범위(Min~Max, 양끝 포함) 안이면 성공. */
	LYRATUNEREDITOR_API TValueOrError<void, FString> CheckValue(const FTunerStatDesc& Desc, double Value);

	/**
	 * 범위 검사를 통과한 경우에만 메모리에 쓴다(저장 안 함). 승인 여부는 검사하지 않으므로
	 * 변경안 Apply 경로에서만 호출한다.
	 */
	LYRATUNEREDITOR_API TValueOrError<void, FString> WriteStatInMemory(FName StatId, double NewValue);

	/** 적용 후 조치를 사람이 읽을 문구로. 승인 대화상자·변경안·리포트에 쓴다. */
	LYRATUNEREDITOR_API FString DescribePostApply(ETunerPostApplyAction Action);
}

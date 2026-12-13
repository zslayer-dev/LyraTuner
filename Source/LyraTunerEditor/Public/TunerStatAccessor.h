#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

struct FTunerStatDesc;

/**
 * 스탯 저장 방식 한 종류(프로퍼티 경로, 커브 키, ScalableFloat 등)를 읽고 쓴다.
 * 새 저장 방식은 이 인터페이스를 구현해 FTunerStatRegistry에 등록한다.
 */
class LYRATUNEREDITOR_API ITunerStatAccessor
{
public:
	virtual ~ITunerStatAccessor() = default;

	/** FTunerStatDesc::AccessorType과 같은 값. */
	virtual FName GetType() const = 0;

	/** 현재 값을 읽는다. 실패하면 오류 문자열. */
	virtual TValueOrError<double, FString> Read(const FTunerStatDesc& Desc) const = 0;

	/** 메모리에만 쓴다(트랜잭션, 저장 안 함). 승인과 범위 검사는 호출 측에서 끝낸 상태여야 한다. */
	virtual TValueOrError<void, FString> WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const = 0;
};

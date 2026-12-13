#pragma once

#include "TunerStatAccessor.h"

/**
 * 리플렉션으로 오브젝트(클래스면 CDO)의 숫자 프로퍼티를 읽고 쓴다.
 * PropertyPath는 점으로 구분하며 중간 단계는 구조체 프로퍼티여야 한다. 예: "Stats.Damage".
 * 마지막 프로퍼티는 float·double·정수형만 지원한다.
 */
class FTunerPropertyPathAccessor : public ITunerStatAccessor
{
public:
	static const FName TypeName;

	virtual FName GetType() const override { return TypeName; }
	virtual TValueOrError<double, FString> Read(const FTunerStatDesc& Desc) const override;
	virtual TValueOrError<void, FString> WriteInMemory(const FTunerStatDesc& Desc, double NewValue) const override;

	/** 주어진 오브젝트(예: PIE 무기 인스턴스)에서 PropertyPath 값을 읽는다. */
	static TValueOrError<double, FString> ReadOnObject(const UObject* Object, const FString& PropertyPath);

	/**
	 * 주어진 오브젝트(PIE 무기 인스턴스 등 런타임 사본)에 PropertyPath 값을 바로 쓰고 다시 읽은 값을 돌려준다.
	 * 트랜잭션·PostEditChange 없이 메모리만 바꾼다. 에셋(CDO)에는 쓰지 말 것: WriteInMemory를 쓴다.
	 */
	static TValueOrError<double, FString> WriteOnObject(UObject* Object, const FString& PropertyPath, double NewValue);
};

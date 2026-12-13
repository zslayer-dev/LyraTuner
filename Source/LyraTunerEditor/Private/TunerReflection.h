#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"
#include "Templates/ValueOrError.h"

namespace LyraTuner::Reflection
{
	/**
	 * 경로로 오브젝트를 불러온다. 클래스 경로면 그 클래스의 CDO를 돌려준다.
	 * 예: "/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C" → 라이플 무기 인스턴스 CDO.
	 */
	TValueOrError<UObject*, FString> LoadTargetObject(const FString& ObjectPath);

	/** FRuntimeFloatCurve 프로퍼티를 찾아 실제로 쓰이는 커브(ExternalCurve 포함)를 복사한다. */
	TValueOrError<void, FString> ReadCurve(const UObject* Owner, const TCHAR* Name, FRichCurve& OutCurve);

	/** float·double·정수 프로퍼티를 double로 읽는다. BP 변수(double)와 C++ float 모두 처리. */
	TValueOrError<double, FString> ReadNumber(const UObject* Owner, const TCHAR* Name);

	/**
	 * TMap<FGameplayTag, 숫자> 프로퍼티에서 태그 이름이 TagName인 값을 읽는다. 없으면 unset.
	 * GameplayTags 모듈에 의존하지 않도록 키 구조체의 TagName(FName) 필드를 리플렉션으로 비교한다.
	 */
	TValueOrError<TOptional<double>, FString> ReadTagMapValue(const UObject* Owner, const TCHAR* MapName, FName TagName);
}

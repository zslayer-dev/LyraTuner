#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerRecoilModel.h"

/** 새 전투 프로필 에셋의 첫 값. */
struct LYRATUNEREDITOR_API FTunerCombatProfileSpec
{
	/** 에셋 이름 CP_<WeaponId>. 영문·숫자·밑줄만. */
	FString WeaponId;
	/** 무기 인스턴스 BP 클래스 경로(예: /ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C). */
	FString WeaponInstanceClassPath;
	FTunerRecoilParams Recoil;
	int32 BurstCount = 0;
	float BurstCooldown = 0.0f;
};

namespace LyraTuner
{
	/** 전투 프로필 에셋 폴더. */
	inline constexpr const TCHAR* CombatProfileFolder = TEXT("/LyraTuner/Combat");

	/** /LyraTuner/Combat/CP_<WeaponId> */
	LYRATUNEREDITOR_API FString CombatProfilePackageName(const FString& WeaponId);

	/** 에셋을 쓰기 전 입력 검증(Id 문자, 클래스 경로 형식, 반동·점사 값 범위). 클래스 존재는 확인하지 않는다. */
	LYRATUNEREDITOR_API bool ValidateCombatProfileSpec(const FTunerCombatProfileSpec& Spec, FString& OutError);

	/** v0.7 S2 첫 값(사용자 12-10 승인): Rifle, Pistol. 그 밖의 Id면 빈 Id를 돌려준다. */
	LYRATUNEREDITOR_API FTunerCombatProfileSpec DefaultCombatProfileSpec(const FString& WeaponId);

	/**
	 * 전투 프로필 에셋을 새로 만들고 저장한 뒤 소스 컨트롤에 add한다(UDataAssetFactory + IAssetTools::CreateAsset).
	 * 입력이 잘못됐거나, 무기 인스턴스 클래스를 못 찾거나, 같은 이름 에셋이 이미 있으면 아무 것도 쓰지 않고 에러.
	 * 성공하면 저장한 파일 경로. 이후 값 변경은 승인 경로로만.
	 */
	LYRATUNEREDITOR_API TValueOrError<FString, FString> CreateCombatProfile(const FTunerCombatProfileSpec& Spec);
}

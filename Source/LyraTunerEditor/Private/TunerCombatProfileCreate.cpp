#include "TunerCombatProfileCreate.h"

#include "AssetToolsModule.h"
#include "Factories/DataAssetFactory.h"
#include "FileHelpers.h"
#include "IAssetTools.h"
#include "Misc/PackageName.h"
#include "SourceControlHelpers.h"
#include "TunerCombatProfile.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogLyraTunerCombatCreate, Log, All);

FString LyraTuner::CombatProfilePackageName(const FString& WeaponId)
{
	return FString::Printf(TEXT("%s/CP_%s"), CombatProfileFolder, *WeaponId);
}

bool LyraTuner::ValidateCombatProfileSpec(const FTunerCombatProfileSpec& Spec, FString& OutError)
{
	if (Spec.WeaponId.IsEmpty() || Spec.WeaponId.Len() > 32)
	{
		OutError = TEXT("WeaponId는 1~32자여야 함");
		return false;
	}
	for (const TCHAR Ch : Spec.WeaponId)
	{
		if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
		{
			OutError = FString::Printf(TEXT("WeaponId '%s'에 영문·숫자·밑줄 밖의 문자"), *Spec.WeaponId);
			return false;
		}
	}
	// 클래스 경로는 /패키지.클래스_C 형식
	if (!Spec.WeaponInstanceClassPath.StartsWith(TEXT("/")) || !Spec.WeaponInstanceClassPath.Contains(TEXT(".")))
	{
		OutError = FString::Printf(TEXT("WeaponInstanceClassPath '%s'는 /패키지.클래스 형식이어야 함"), *Spec.WeaponInstanceClassPath);
		return false;
	}
	FString ValueError;
	if (!FTunerRecoilModel::Validate(Spec.Recoil, ValueError) || !FTunerRecoilModel::ValidateBurst(Spec.BurstCount, Spec.BurstCooldown, ValueError))
	{
		OutError = ValueError;
		return false;
	}
	return true;
}

FTunerCombatProfileSpec LyraTuner::DefaultCombatProfileSpec(const FString& WeaponId)
{
	FTunerCombatProfileSpec Spec;
	if (WeaponId == TEXT("Rifle"))
	{
		Spec.WeaponId = WeaponId;
		Spec.WeaponInstanceClassPath = TEXT("/ShooterCore/Weapons/Rifle/B_WeaponInstance_Rifle.B_WeaponInstance_Rifle_C");
		Spec.Recoil.VerticalKickDeg = 0.45f;
		Spec.Recoil.HorizontalKickDeg = 0.2f;
		Spec.Recoil.FirstShotScale = 1.3f;
		Spec.Recoil.RecoveryDelay = 0.15f;
		Spec.Recoil.RecoveryRateDegPerSec = 10.0f;
		Spec.Recoil.PatternSeed = 7;
	}
	else if (WeaponId == TEXT("Pistol"))
	{
		Spec.WeaponId = WeaponId;
		Spec.WeaponInstanceClassPath = TEXT("/ShooterCore/Weapons/Pistol/B_WeaponInstance_Pistol.B_WeaponInstance_Pistol_C");
		Spec.Recoil.VerticalKickDeg = 1.2f;
		Spec.Recoil.HorizontalKickDeg = 0.3f;
		Spec.Recoil.FirstShotScale = 1.0f;
		Spec.Recoil.RecoveryDelay = 0.1f;
		Spec.Recoil.RecoveryRateDegPerSec = 15.0f;
		Spec.Recoil.PatternSeed = 11;
	}
	return Spec;
}

TValueOrError<FString, FString> LyraTuner::CreateCombatProfile(const FTunerCombatProfileSpec& Spec)
{
	FString Error;
	if (!ValidateCombatProfileSpec(Spec, Error))
	{
		return MakeError(Error);
	}
	const FString PackageName = CombatProfilePackageName(Spec.WeaponId);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		return MakeError(FString::Printf(TEXT("%s 이미 있음(덮어쓰지 않음, 값 변경은 승인 경로로)"), *PackageName));
	}
	// 없는 패키지를 LoadObject하면 엔진 경고가 남으므로 먼저 패키지 존재를 본다
	const FSoftObjectPath ClassPath(Spec.WeaponInstanceClassPath);
	UClass* WeaponClass = FPackageName::DoesPackageExist(ClassPath.GetLongPackageName())
		? LoadObject<UClass>(nullptr, *Spec.WeaponInstanceClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet)
		: nullptr;
	if (!WeaponClass)
	{
		return MakeError(FString::Printf(TEXT("무기 인스턴스 클래스를 찾지 못함: %s"), *Spec.WeaponInstanceClassPath));
	}

	UDataAssetFactory* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = UTunerCombatProfile::StaticClass();
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	UTunerCombatProfile* Profile = Cast<UTunerCombatProfile>(AssetTools.CreateAsset(
		FPackageName::GetShortName(PackageName), CombatProfileFolder, UTunerCombatProfile::StaticClass(), Factory, TEXT("LyraTuner")));
	if (!Profile)
	{
		return MakeError(FString::Printf(TEXT("CreateAsset 실패: %s"), *PackageName));
	}

	Profile->WeaponInstanceClass = TSoftClassPtr<UObject>(WeaponClass);
	Profile->VerticalKickDeg = Spec.Recoil.VerticalKickDeg;
	Profile->HorizontalKickDeg = Spec.Recoil.HorizontalKickDeg;
	Profile->FirstShotScale = Spec.Recoil.FirstShotScale;
	Profile->RecoveryDelay = Spec.Recoil.RecoveryDelay;
	Profile->RecoveryRateDegPerSec = Spec.Recoil.RecoveryRateDegPerSec;
	Profile->PatternSeed = Spec.Recoil.PatternSeed;
	Profile->BurstCount = Spec.BurstCount;
	Profile->BurstCooldown = Spec.BurstCooldown;
	Profile->MarkPackageDirty();

	UPackage* Package = Profile->GetPackage();
	if (!UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty*/ false))
	{
		return MakeError(FString::Printf(TEXT("저장 실패: %s (메모리에 남은 에셋은 에디터에서 정리 필요)"), *PackageName));
	}
	const FString Filename = USourceControlHelpers::PackageFilename(Package);
	if (!USourceControlHelpers::CheckOutOrAddFile(Filename, /*bSilent*/ true))
	{
		UE_LOG(LogLyraTunerCombatCreate, Warning, TEXT("저장했지만 소스 컨트롤 add 실패: %s"), *Filename);
	}
	UE_LOG(LogLyraTunerCombatCreate, Log, TEXT("전투 프로필 생성: %s -> %s"), *PackageName, *Spec.WeaponInstanceClassPath);
	return MakeValue(Filename);
}

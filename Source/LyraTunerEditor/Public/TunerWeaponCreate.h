#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerWeaponRecipe.h"
#include "TunerWeaponValidate.h"

#include "TunerWeaponCreate.generated.h"

/** CreateWeapon 결과(v0.6 S3). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponCreateResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString WeaponId;

	/** 생성 폴더. 예: "/LyraTuner/Generated/Revolver". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DestFolder;

	/** 만든 패키지 이름. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Packages;

	/** 저장·p4 add한 파일(default CL). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Files;

	/** 레시피 수치를 저장 후 다시 읽은 값(생성 무기 StatId). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerStatOverride> Stats;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;

	/** 생성 직후 검증기를 돌렸고 결과(Validation)가 있으면 true(S5, CreateAndValidateWeapon). 검증 오류면 false + ValidationError. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bValidated = false;

	/** 레시피 수치를 기대값으로 한 검증 결과(규칙 7개). 실패해도 생성은 되돌리지 않는다(삭제는 사람 판단). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponValidation Validation;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString ValidationError;
};

/** 실패 주입 단계(수동 테스트용). */
enum class ETunerWeaponCreateStage : uint8
{
	None,
	/** AdvancedCopy 결과를 실패로 본다(복사는 실제로 일어남). */
	DuringCopy,
	AfterCopy,
	/** 전투 프로필 사본 클래스 지정 뒤(v0.7 S6). */
	AfterCombatProfile,
	/** 상속 재연결·수치 기록 뒤, 저장 전. */
	AfterStats,
	/** 저장·p4 add 뒤. */
	AfterAdd,
	/** 마지막 값 확인이 불일치한 것으로 본다. */
	AtVerify,
};

/** CreateWeapon의 환경. 테스트에서 재검증 조건과 실패를 바꿔 끼운다. 비어 있으면 실제 에디터 상태. */
struct FTunerWeaponCreateEnv
{
	TFunction<bool(const FString& PackageFolder)> FolderExists;
	TFunction<bool(const FString& PackageName)> BasePackageExists;
	TFunction<TValueOrError<double, FString>(FName StatId)> ReadBaseStat;
	TFunction<bool()> IsSourceControlReady;
	TFunction<bool()> IsPIERunning;
	ETunerWeaponCreateStage FailAt = ETunerWeaponCreateStage::None;
};

namespace LyraTuner::Weapon
{
	/** 계획을 보여 주고 승인 여부를 돌려준다. */
	using FWeaponApprover = TFunction<bool(const FTunerWeaponPlan&)>;

	/** 에디터 모달 예/아니오 대화상자(복제·공유 목록, 수치, 미리보기, 근거). 자동화 테스트 중엔 엔진이 '아니오'를 돌려준다. */
	LYRATUNEREDITOR_API bool ShowWeaponApprovalDialog(const FTunerWeaponPlan& Plan);

	/**
	 * 계획(PlanWeapon)대로 무기를 만든다. 계획은 한 번만 쓴다(성공·실패·거절 모두 폐기).
	 * 재검증(SCC 켜짐, PIE 아님, 대상 폴더 없음, 기반 에셋 있음, 기반 값 = 계획) -> 승인 -> AdvancedCopy
	 * -> 상속 참조 재연결 -> 생성 스탯 등록·수치 기록 -> BP 컴파일·저장·p4 add(default CL) -> 레지스트리 스캔 -> 값 확인.
	 * 복사 뒤 어느 단계든 실패하면 만든 것(파일·add·스탯 등록·빈 폴더)을 정리하고 오류를 돌려준다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponCreateResult, FString> CreateWeapon(
		const FGuid& PlanId, const FWeaponApprover& Approver = &ShowWeaponApprovalDialog);

	/** 환경을 바꿔 끼운 버전(테스트용). */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponCreateResult, FString> CreateWeapon(
		const FGuid& PlanId, const FWeaponApprover& Approver, const FTunerWeaponCreateEnv& Env);

	/**
	 * MCP CreateWeapon의 코어(S5): 계획의 레시피를 복사해 두고 CreateWeapon, 성공하면 레시피 수치를 기대값으로 ValidateWeapon.
	 * 검증은 생성 폴더의 상위를 DestRoot로 쓴다. 검증 실패·오류는 결과에만 남기고 생성은 되돌리지 않는다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponCreateResult, FString> CreateAndValidateWeapon(
		const FGuid& PlanId, const FWeaponApprover& Approver = &ShowWeaponApprovalDialog);

	/** 검증 결과를 생성 결과에 합친다(bValidated·Validation·ValidationError, 마크다운에 검증 절). 쓰기 없음, 테스트용으로 분리. */
	LYRATUNEREDITOR_API void AttachValidation(FTunerWeaponCreateResult& Result, const TValueOrError<FTunerWeaponValidation, FString>& Validation);

	/**
	 * 생성 무기를 지운다: 패키지 에셋 삭제(파일·p4 add 되돌림 포함), 스탯 등록 해제, 빈 폴더 삭제.
	 * Create 실패 정리와 수동 테스트 정리에 쓴다. 남은 것(파일, add, 폴더)이 있으면 오류.
	 */
	LYRATUNEREDITOR_API TValueOrError<void, FString> DeleteGeneratedWeapon(
		const FString& WeaponId, const FString& DestFolder, const TArray<FString>& Packages);
}

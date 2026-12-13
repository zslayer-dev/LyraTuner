#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerStatDesc.h"
#include "TunerWeaponRecipe.h"

/** 기반 무기별 복제 표의 한 줄(원본 패키지와 사슬 역할). */
struct FTunerWeaponCopySource
{
	FName Role;
	FString SourcePackage;
};

/** 부모 기본값 상속이라 생성 후 사본 CDO에 명시 설정해야 하는 참조(내부 조사 노트 "무기 복제" 후처리 1). */
struct FTunerInheritedRewire
{
	/** 설정할 쪽의 역할. 예: "FireAbility". */
	FName ReferencerRole;
	FName PropertyName;
	/** 가리킬 대상의 역할. 예: "DamageEffect". */
	FName TargetRole;
};

/**
 * 수치 사슬의 링크 하나(검증기 규칙 (3), S4). FromRole 에셋(BP면 CDO)에서 PropertyPath를 따라간 값에 ToRole 사본이 있어야 한다.
 * PropertyPath: '.'로 이은 프로퍼티 이름, 배열 전체는 "Name[*]". 예: "Fragments[*].EquipmentDefinition".
 */
struct FTunerWeaponChainLink
{
	FName FromRole;
	FString PropertyPath;
	FName ToRole;
};

/** 기반 무기 하나의 복제 표(S1에서 확정). 여기 없는 의존성은 공유(원본 참조 유지). */
struct FTunerWeaponCopyTable
{
	FName BaseWeapon;
	TArray<FTunerWeaponCopySource> Copies;
	TArray<FTunerInheritedRewire> InheritedRewires;
	/** ID -> WID -> 인스턴스·AbilitySet -> GA -> GE 링크(S4). */
	TArray<FTunerWeaponChainLink> Chain;

	/**
	 * 외형 사슬(S6.5, 레시피 Tint가 있을 때만 복제): WeaponActor(B_) -> Mesh(SK_) -> Material(MI_).
	 * 없으면 외형은 원본 공유(기존 생성 무기 Revolver·Magnum).
	 */
	TArray<FTunerWeaponCopySource> AppearanceCopies;

	/**
	 * 외형 사슬 링크. PropertyPath가 '@'로 시작하면 리플렉션 경로가 아니라 특수 읽기(검증기 Gather):
	 * "@SkeletalMeshTemplates" = BP 계층의 SkeletalMeshComponent 템플릿(SCS + 상속 오버라이드) 메시,
	 * "@Materials" = USkeletalMesh::GetMaterials()의 머티리얼(5.8에서 Materials 프로퍼티는 transient, SkeletalMesh.h:908-910).
	 */
	TArray<FTunerWeaponChainLink> AppearanceChain;

	/** MI 사본에서 바꿀 벡터 파라미터(S6.5 스파이크로 화면 반영 확인, 내부 조사 노트 "무기 외형 복제"). */
	FName TintParameter;

	/**
	 * 전투 프로필 사슬(v0.7 S6, 레시피 Combat이 있을 때만 복제): 역할 "CombatProfile" 하나.
	 * 사본의 WeaponInstanceClass는 Create가 역할 "WeaponInstance" 사본 클래스로 명시 설정한다(검증기 규칙 7).
	 */
	TArray<FTunerWeaponCopySource> CombatCopies;
};

namespace LyraTuner::Weapon
{
	/** 전투 프로필 복제 역할 이름. */
	inline const FName CombatProfileRole(TEXT("CombatProfile"));
	/** 전투 프로필이 가리킬 무기 인스턴스 역할 이름. */
	inline const FName WeaponInstanceRole(TEXT("WeaponInstance"));
}

/** PlanWeapon의 환경. 테스트에서 폴더 검사를 바꿔 끼운다. */
struct FTunerWeaponPlanEnv
{
	/** 생성 폴더의 상위. 기본 "/LyraTuner/Generated". */
	FString DestRoot = TEXT("/LyraTuner/Generated");

	/** 패키지 경로 폴더에 에셋이나 디스크 폴더가 있으면 true. 비어 있으면 AssetRegistry + 디스크로 검사. */
	TFunction<bool(const FString& PackageFolder)> FolderExists;
};

/**
 * v0.6 무기 레시피 검사와 생성 계획. 쓰기 없음(에셋·디스크·리비전 컨트롤 변화 0).
 * 거부: 없는 기반 무기, 이름 규칙 위반, 대상 폴더 있음, 미지원 스탯, 안전 범위 밖, 없는 출처.
 */
namespace LyraTuner::Weapon
{
	/** 복제 표가 있는 기반 무기. 지금은 Pistol만. */
	LYRATUNEREDITOR_API TArray<FName> GetSupportedBaseWeapons();

	/** 기반 무기의 복제 표. 없으면 nullptr. */
	LYRATUNEREDITOR_API const FTunerWeaponCopyTable* FindCopyTable(FName BaseWeapon);

	/** 새 무기 Id 형식만: 영문으로 시작하는 영문·숫자 2~32자(중복 검사 없음, 검증기 규칙 (6)이 따로 쓴다). */
	LYRATUNEREDITOR_API TValueOrError<void, FString> CheckWeaponIdFormat(const FString& NewWeaponId);

	/** 새 무기 Id 규칙: 형식 + 기존 무기 Id와 겹치지 않음. 생성된 무기도 기존 무기로 치므로 생성 후 검증에는 쓰지 않는다. */
	LYRATUNEREDITOR_API TValueOrError<void, FString> CheckWeaponId(const FString& NewWeaponId);

	/** 사본 패키지 이름: 에셋 이름의 기반 무기 이름을 새 Id로 바꿔 DestFolder 아래에. 이름에 기반 무기 이름이 없으면 오류. */
	LYRATUNEREDITOR_API TValueOrError<FString, FString> MakeDestPackageName(const FString& SourcePackage, FName BaseWeapon,
		const FString& NewWeaponId, const FString& DestFolder);

	/** 레시피 Tint 파싱(S6.5): "" = unset(외형 공유), "#RRGGBB"(대소문자 무관) = sRGB 색. 그 밖은 오류. */
	LYRATUNEREDITOR_API TValueOrError<TOptional<FLinearColor>, FString> ParseTint(const FString& Tint);

	/** 레시피를 검사하고 계획을 만들어 메모리에 보관한다. 에셋은 읽기만 한다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponPlan, FString> PlanWeapon(const FTunerWeaponRecipe& Recipe);

	/** 환경을 바꿔 끼운 버전(테스트용). */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponPlan, FString> PlanWeapon(const FTunerWeaponRecipe& Recipe, const FTunerWeaponPlanEnv& Env);

	/** 보관 중인 계획. 없으면 unset. */
	LYRATUNEREDITOR_API TOptional<FTunerWeaponPlan> FindWeaponPlan(const FGuid& PlanId);

	/** 보관 중인 계획을 꺼내고 지운다(Create는 계획을 한 번만 쓴다, S3). 없으면 unset. */
	LYRATUNEREDITOR_API TOptional<FTunerWeaponPlan> TakeWeaponPlan(const FGuid& PlanId);

	/** 복제 표 사본 클래스 경로("<사본 패키지>.<이름>_C"). 역할이 없거나 이름 규칙 위반이면 빈 문자열. */
	LYRATUNEREDITOR_API FString MakeCopyClassPath(const FTunerWeaponCopyTable& Table, FName Role, const FString& WeaponId, const FString& DestFolder);

	/** 생성 폴더에 전투 프로필 사본(CP_<Id>)이 있는지(디스크 또는 메모리). */
	LYRATUNEREDITOR_API bool HasCombatCopy(const FTunerWeaponCopyTable& Table, const FString& WeaponId, const FString& DestFolder);

	/**
	 * 생성 무기의 StatDesc 사본(S3). 기반 무기 스탯 중 에셋이 복제 세트 안에 있는 것만, ObjectPath를 사본 패키지로 바꾸고
	 * 범위·접근기·적용 후 조치는 그대로 둔다. StatId는 "<NewWeaponId>.<이름>". 레지스트리에는 등록하지 않는다.
	 * 전투 프로필 사본이 있으면(HasCombatCopy) 전투 스탯(반동 5 + 점사 2)도 넣는다(v0.7 S6).
	 */
	LYRATUNEREDITOR_API TArray<FTunerStatDesc> MakeGeneratedStatDescs(FName BaseWeapon, const FString& NewWeaponId, const FString& DestFolder);

	/**
	 * 디스크의 DestRoot/<Id>/ 폴더(이름이 '_'로 시작하면 제외)에서 복제 표의 사본 패키지가 모두 있는 무기를 찾아
	 * 스탯을 레지스트리에 등록한다. 에디터 시작 때 호출. 등록한 무기 수.
	 */
	LYRATUNEREDITOR_API int32 RegisterGeneratedWeapons(const FString& DestRoot = TEXT("/LyraTuner/Generated"));

	/**
	 * 생성 무기 하나를 런타임에 등록한다(S5): 스탯(레지스트리) + 시뮬·PIE 무기 표(인스턴스·발사 GA·아이템 정의 사본 클래스).
	 * 에디터 시작(RegisterGeneratedWeapons)과 Create가 이것만 쓴다. 등록한 스탯 수, 시뮬 등록 실패면 오류(스탯은 해제).
	 */
	LYRATUNEREDITOR_API TValueOrError<int32, FString> RegisterGeneratedRuntime(FName BaseWeapon, const FString& WeaponId, const FString& DestFolder);

	/** RegisterGeneratedRuntime의 반대: 스탯·시뮬 등록 해제. */
	LYRATUNEREDITOR_API void UnregisterGeneratedRuntime(const FString& WeaponId);
}

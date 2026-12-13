#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerWeaponRecipe.h"

#include "TunerWeaponValidate.generated.h"

struct FTunerWeaponCopyTable;

/** 검증 규칙 하나의 결과(v0.6 S4). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponRuleResult
{
	GENERATED_BODY()

	/** 1~6. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 Rule = 0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPassed = false;

	/** 판정 근거. 실패 항목은 "FAIL "로 시작한다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Evidence;
};

/** 생성 무기 검증 결과(규칙 7개, 7은 v0.7 S6 전투 프로필). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponValidation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString WeaponId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName BaseWeapon;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPassed = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerWeaponRuleResult> Rules;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

/** 그래프 노드: 복제 표의 한 줄(원본 -> 사본)과 그 상태. */
struct FTunerWeaponGraphNode
{
	FName Role;
	FString SourcePackage;
	FString DestPackage;
	bool bDestExists = false;
	bool bDestLoaded = false;
	/** 사본 패키지의 디스크 의존성(AssetRegistry, /Script 제외). */
	TArray<FString> DestDependencies;
	/** 원본 패키지가 메모리에서 dirty. */
	bool bSourceDirty = false;
	/** 원본 파일이 p4에서 열림(체크아웃·add·삭제). */
	bool bSourceOpened = false;
};

/** 사슬 링크의 실효값: FromRole 사본에서 PropertyPath를 따라 읽은 값이 가리키는 패키지들. */
struct FTunerWeaponGraphLink
{
	FName FromRole;
	FString PropertyPath;
	FName ToRole;
	TArray<FString> TargetPackages;
	/** 읽기 실패 사유(프로퍼티 없음 등). 비어 있으면 읽음. */
	FString ReadError;
};

/** 생성 무기 스탯 하나. */
struct FTunerWeaponGraphStat
{
	FName StatId;
	/** 스탯 에셋의 사본 패키지. 이 노드가 없거나 로드 실패면 규칙 (4)는 건너뛴다. */
	FString Package;
	bool bRead = false;
	double Value = 0.0;
	FString ReadError;
	/** 기대값(레시피 또는 기반 값). 없으면 읽힘·범위만 본다. */
	TOptional<double> Expected;
	/** 안전 범위 검사 실패 사유. 비어 있으면 범위 안. */
	FString RangeError;
};

/** 검증기 입력. 실제 에디터에서 GatherWeaponGraph가 모으고, 테스트는 가짜로 만든다. */
struct FTunerWeaponGraph
{
	FString WeaponId;
	FName BaseWeapon;
	/** 예: "/LyraTuner/Generated". 폴더 = DestRoot/WeaponId. */
	FString DestRoot;
	TArray<FTunerWeaponGraphNode> Nodes;
	TArray<FTunerWeaponGraphLink> Links;
	TArray<FTunerWeaponGraphStat> Stats;
	/** 무기 폴더 안에 실제로 있는 패키지. */
	TArray<FString> FolderPackages;
	/** 같은 DestRoot의 다른 무기 폴더 이름('_' 시작 제외, 자기 자신 제외). */
	TArray<FString> OtherFolders;
	/** 생성 무기가 아닌 무기 Id(기반 무기, 시뮬 무기). */
	TArray<FString> ReservedIds;
	bool bSourceControlAvailable = false;

	/**
	 * 외형 사슬 사본이 하나라도 있음(S6.5). true면 Nodes에 외형 노드 3개가 들어가고(없는 것도 노드로),
	 * (1)(2)(3)(5)(6)이 외형까지 본다. false면 외형은 원본 공유로 보고 넘어간다(Revolver·Magnum).
	 */
	bool bHasAppearance = false;

	/** MI 사본에서 읽은 색 파라미터. 읽지 못하면 unset. */
	TOptional<FLinearColor> TintValue;

	/** 기대 색(레시피 Tint). unset이면 (4)는 색을 보지 않는다. */
	TOptional<FLinearColor> ExpectedTint;

	/**
	 * 전투 프로필 사본(CP_<Id>)이 있음(v0.7 S6). true면 Nodes에 CombatProfile 노드가 들어가고 (1)(2)(5)(6)이 그것도 본다.
	 * false면 (7)은 해당 없음(통과, 반동·점사 없는 생성 무기).
	 */
	bool bHasCombat = false;

	/** 프로필 사본의 WeaponInstanceClass(소프트 경로 문자열). 읽지 못하면 CombatReadError. */
	FString CombatClassPath;
	FString CombatReadError;

	/** 가리켜야 할 클래스: 사본 무기 인스턴스 "<패키지>.<이름>_C". */
	FString ExpectedCombatClassPath;
};

/**
 * v0.6 S4 생성 무기 검증기. AI 없음, 쓰기 없음.
 * 규칙: (1) 사본 존재·로드 (2) 사본 의존성에 복제 세트 원본 없음 (3) 사슬 완결(CDO 실효값)
 * (4) 수치 = 기대값 (5) 원본 dirty·p4 열림 없음 (6) 이름·폴더·Id·중복
 * (7) 전투 프로필 사본이 있으면 사본 무기 인스턴스 클래스를 가리킴(v0.7 S6, 원본 클래스를 가리키면 실패).
 * 사본이 없거나 로드 실패한 노드는 (1)에서만 실패하고 (2)(3)(4)는 그 노드를 건너뛴다.
 * 외형(S6.5): 외형 사본이 하나라도 있으면 3개 모두 있어야 하고((1)), 외형 사슬 링크도 (3)에서 본다.
 * (4)의 색 검사는 MI 파라미터 값만 본다(화면 반영은 PIE로 따로 확인, 내부 조사 노트 "무기 외형 복제").
 */
namespace LyraTuner::Weapon
{
	/** 판정 코어(순수 함수). Graph와 기반 무기 복제 표만 본다. */
	LYRATUNEREDITOR_API FTunerWeaponValidation ValidateWeaponGraph(const FTunerWeaponGraph& Graph, const FTunerWeaponCopyTable& Table);

	/**
	 * 실제 에디터 상태로 그래프를 모은다(로드·AssetRegistry·p4 상태·스탯 읽기). 에셋은 쓰지 않는다.
	 * ExpectedStats: 레시피 오버라이드(기반 Id "Pistol.Damage" 또는 생성 Id "Revolver.Damage"). 비어 있으면 기대값 없음(읽힘·범위만).
	 * 비어 있지 않으면 나머지 생성 스탯의 기대값 = 기반 무기 현재 값. 이 무기에 없는 StatId가 있으면 오류.
	 * 기반 무기 = 사본이 가장 많이 있는 복제 표. 하나도 없으면 오류.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponGraph, FString> GatherWeaponGraph(const FString& WeaponId,
		const TArray<FTunerStatOverride>& ExpectedStats, const FString& DestRoot = TEXT("/LyraTuner/Generated"),
		const FString& ExpectedTint = FString());

	/** Gather + ValidateWeaponGraph. 결과 마크다운을 로그에 남긴다. ExpectedTint: 레시피 Tint("" = 색 검사 안 함, 형식 오류면 오류). */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponValidation, FString> ValidateWeapon(const FString& WeaponId,
		const TArray<FTunerStatOverride>& ExpectedStats, const FString& DestRoot = TEXT("/LyraTuner/Generated"),
		const FString& ExpectedTint = FString());
}

#pragma once

#include "CoreMinimal.h"
#include "TunerChangeProposal.h"

#include "TunerWeaponRecipe.generated.h"

/** 레시피의 수치 변경 하나. 기반 무기의 StatDesc id와 새 값. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerStatOverride
{
	GENERATED_BODY()

	/** 기반 무기의 스탯 Id. 예: "Pistol.Damage". 생성 무기에서는 "Revolver.Damage"가 된다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FName StatId;

	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	double Value = 0.0;
};

/** 새 무기 레시피. LLM이 요청을 해석해 만들고, C++가 검사한다(v0.6). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponRecipe
{
	GENERATED_BODY()

	/** 새 무기 Id. 영문으로 시작하는 영문·숫자(2~32자). 예: "Revolver". 에셋 이름의 기반 무기 이름을 이것으로 바꾼다. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FString NewWeaponId;

	/** 기반 무기 Id. 지금은 "Pistol"만. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FName BaseWeapon;

	/** 기반 무기 대비 바꿀 수치. 비어 있으면 기반 무기와 같은 수치로 복제. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	TArray<FTunerStatOverride> StatOverrides;

	/** 근거 청크·문서 id(v0.5 출처 검사). 빈 배열 = 기획자 지정. */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	TArray<FString> SourceIds;

	/** 사람이 읽을 이유(승인 대화상자에 표시). */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FString Reason;

	/**
	 * 외형 색(v0.6 S6.5). "" = 외형은 기반 무기와 공유(액터·메시·머티리얼 복제 안 함).
	 * "#RRGGBB" = 외형 사슬(B_ 액터·SK 메시·MI 머티리얼)도 복제하고 MI 사본의 색 파라미터를 이 색으로.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	FString Tint;

	/**
	 * 전투 프로필(반동·점사) 오버라이드(v0.7 S6). 기반 무기의 전투 스탯 Id와 새 값. 예: "Pistol.RecoilVerticalKick", "Pistol.BurstCount".
	 * 비어 있음 = 전투 프로필 없음(v0.6과 같음, 생성 무기에 반동·점사 없음).
	 * 하나라도 있으면 기반 무기 프로필(CP_<Base>)을 생성 폴더에 CP_<Id>로 복제하고, 여기 없는 값은 기반 값 그대로.
	 * 전투 스탯은 StatOverrides가 아니라 여기에만 넣는다.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "LyraTuner")
	TArray<FTunerStatOverride> Combat;
};

/** 복제할 에셋 하나: 원본 패키지 -> 생성 폴더의 사본 패키지. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponCopyEntry
{
	GENERATED_BODY()

	/** 사슬에서의 역할. 예: "ItemDefinition", "DamageEffect". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName Role;

	/** 원본 패키지 이름. 예: "/ShooterCore/Weapons/Pistol/ID_Pistol". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString SourcePackage;

	/** 사본 패키지 이름. 예: "/LyraTuner/Generated/Revolver/ID_Revolver". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DestPackage;
};

/** 사본 안의 참조 하나. 교체(복제 세트 안을 가리킴)이거나 공유(원본 그대로). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponRef
{
	GENERATED_BODY()

	/** 참조하는 쪽(사본 패키지 이름). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Referencer;

	/** 원본에서 가리키던 패키지. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString OriginalTarget;

	/** 교체 후 가리킬 사본 패키지. 공유 참조면 비어 있다(원본 그대로). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString NewTarget;

	/**
	 * 부모 BP 기본값을 상속해 디스크 의존성에 나타나지 않는 참조. AdvancedCopy가 바꾸지 못하므로
	 * 생성 후 사본 CDO에 명시 설정한다(v0.6 S1, 내부 조사 노트 "무기 복제" 후처리 1).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bInherited = false;

	/** 상속 참조면 설정할 프로퍼티 이름. 예: "GE_Damage". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName PropertyName;
};

/** 수치 변경 하나(기반 무기 현재 값 -> 레시피 값). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponStatChange
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName BaseStatId;

	/** 생성 무기의 스탯 Id. 예: "Revolver.Damage". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName NewStatId;

	/** 생성 무기 StatDesc의 ObjectPath(사본 패키지). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString NewObjectPath;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString PropertyPath;

	/** 계획 때 읽은 기반 무기 값. Create 때 다시 읽어 다르면 거부한다(S3). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double OldValue = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double NewValue = 0.0;
};

/** 탄퍼짐 시뮬 결과 요약(기본 시나리오: 조준·정지 10발, 무기 발사 간격). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponSimSummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double FirstShotDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double LastShotDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MaxShotDeg = 0.0;

	/** 발별 퍼짐 평균. 10발째·최대가 heat 상한에 포화돼도 차이가 보이도록. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double MeanShotDeg = 0.0;

	/** 마지막 발 이후 최소 퍼짐 복귀 시간(초). 못 돌아오면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double RecoveryTimeSecs = -1.0;
};

/** 처치 발 수 미리보기(20m, 모두 명중 가정). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponKillSummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double DamagePerShotBody = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotsToKillBody = -1;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 ShotsToKillWeakSpot = -1;
};

/** 전투 프로필 미리보기(v0.7 S6): 반동 시뮬 10발(무기 기본 간격) + 점사. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponCombatSummary
{
	GENERATED_BODY()

	/** 10발째 사격 직후 누적 수직 반동(°). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double VerticalAccumDeg = 0.0;

	/** 마지막 발 뒤 반동 회복 시간(초). 못 돌아오면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double RecoveryTimeSecs = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	int32 BurstCount = 0;

	/** 점사 1회 시간(초, 첫 발 ~ 차단 해제). 점사 끔이면 -1. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double BurstCycleTimeSecs = -1.0;
};

/** PlanWeapon 결과. 쓰기 없이 만들고 메모리에만 보관한다(Create는 S3). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerWeaponPlan
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FGuid PlanId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponRecipe Recipe;

	/** 생성 폴더. 예: "/LyraTuner/Generated/Revolver". */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DestFolder;

	/** 복제할 에셋. 외형 복제면 수치 사슬 뒤에 외형 사슬(WeaponActor·Mesh·Material)이 붙는다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerWeaponCopyEntry> Copies;

	/** 레시피 Tint가 있어 외형 사슬도 복제하는지(S6.5). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bCopyAppearance = false;

	/** 외형 복제 때 MI 사본에 넣을 색과 파라미터 이름. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FLinearColor TintColor = FLinearColor::White;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName TintParameter;

	/**
	 * 레시피 Combat이 있어 전투 프로필도 복제하는지(v0.7 S6). true면 Copies에 역할 "CombatProfile" 사본이 있고,
	 * Create가 사본 WeaponInstanceClass를 사본 무기 인스턴스 클래스로 명시 설정한다.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bCopyCombat = false;

	/** 사본 프로필이 가리킬 클래스 경로(사본 무기 인스턴스 "<패키지>.<이름>_C"). bCopyCombat일 때만. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString CombatInstanceClassPath;

	/** 사본으로 교체될 참조(상속 참조 재연결 포함). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerWeaponRef> Rewires;

	/** 원본을 그대로 가리킬 공유 참조. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerWeaponRef> Shared;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerWeaponStatChange> StatChanges;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerSourceRef> Sources;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponSimSummary SpreadBefore;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponSimSummary SpreadAfter;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponKillSummary KillBefore;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponKillSummary KillAfter;

	/** 전투 프로필 미리보기(bCopyCombat일 때만 채움). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponCombatSummary CombatBefore;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FTunerWeaponCombatSummary CombatAfter;

	/** 사람이 읽을 계획(마크다운). 승인 대화상자·MCP 결과에 쓴다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Markdown;
};

#pragma once

#include "CoreMinimal.h"
#include "TunerStatDesc.h"

#include "TunerChangeProposal.generated.h"

/** 변경안의 상태. */
UENUM(BlueprintType)
enum class ETunerProposalState : uint8
{
	/** 제안됨. 아직 적용 전. */
	Proposed,
	/** 메모리에 적용됨(저장 전). */
	Applied,
	/** 체크아웃 후 에셋에 저장됨. */
	Saved,
	/** 승인 대화상자에서 사람이 거부함. 값은 바뀌지 않음. */
	Rejected,
	/** 적용 실패 또는 무효(값이 그 사이 바뀜 등). FailReason 참고. */
	Failed,
};

/** 변경안의 근거 하나(기획 문서 청크 또는 문서). C++가 실제로 있는 id인지 확인한 뒤에만 들어간다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSourceRef
{
	GENERATED_BODY()

	/** 넘겨받은 id(청크 id `doc-id#n` 또는 문서 id). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DocId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString DocTitle;

	/** 청크 소제목(문서 id면 빈 문자열). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Heading;

	/** current / superseded. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Status;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Date;

	/** 인용 한 줄(청크 문단 앞부분, 문서 id면 문서 제목). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Quote;
};

/** 변경안 결과를 제원 표(specs.json) 목표 하나와 비교한 결과. 위반이어도 변경안은 만들어진다(경고만). */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerSpecCheck
{
	GENERATED_BODY()

	/** specs.json 목표 id(검사 안 함이면 빈 문자열). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString TargetId;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Metric;

	/** 사람이 읽을 조건(예: "10발째, 조준, 정지"). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Condition;

	/** LessEqual, GreaterEqual, Equal. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Compare;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Target = 0.0;

	/** 변경 전(OldValue) 지표 값. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Before = 0.0;

	/** 변경 후(NewValue) 지표 값. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double After = 0.0;

	/** 계산했는지. false면 Note에 이유(대응 없는 스탯, 제원 표 없음 등). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bChecked = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPassBefore = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bPassAfter = false;

	/** 경고 대상: 변경 후 위반이고 이 변경으로 값이 바뀐 지표. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bWarning = false;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Note;

	/** 목표의 출처 문서 id(specs.json sources). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FString> Sources;
};

/** 스탯 하나의 값 변경안. 에셋을 건드리지 않고 에디터 메모리에만 보관한다. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerChangeProposal
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FGuid Id;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FName StatId;

	/** 제안 시점에 읽은 현재 값. Apply 직전에 다시 읽어 이 값과 같아야 적용된다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double OldValue = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double NewValue = 0.0;

	/** 변경 이유(기획 요청 문장 등). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Reason;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerProposalState State = ETunerProposalState::Proposed;

	/** State가 Failed일 때 이유. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString FailReason;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FDateTime CreatedAt;

	/** 되돌리기 변경안이면 원래 변경안의 Id. 아니면 무효 Guid. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FGuid RevertOf;

	/** 적용 후 게임에 반영되려면 필요한 조치(스탯 설명에서 복사). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	ETunerPostApplyAction PostApply = ETunerPostApplyAction::None;

	/** PostApply를 사람이 읽을 문구. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString PostApplyNote;

	/** 적용할 때 PIE가 돌고 있었으면, PIE 안 무기 인스턴스에 즉시 넣은 결과. PIE가 아니면 빈 문자열. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString LiveApplyNote;

	/** 근거 문서(C++가 확인한 id만). 비어 있으면 기획자 지정. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerSourceRef> Sources;

	/** 제원 표 검사 결과(이 스탯이 바꾸는 지표의 목표만). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	TArray<FTunerSpecCheck> SpecChecks;

	/** SpecChecks 중 bWarning이 하나라도 있으면 true. 경고일 뿐 변경안은 유효하다. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bSpecWarning = false;

	/** 근거·제원 표 요약(변경 전후 표와 승인 대화상자에 그대로 표시). */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FString Grounding;
};

/** 적용 후 현재 값이 변경안의 NewValue와 같은지 확인한 결과. */
USTRUCT(BlueprintType)
struct LYRATUNEREDITOR_API FTunerVerifyResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	FGuid ProposalId;

	/** 변경안의 NewValue. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Expected = 0.0;

	/** 지금 읽은 값. */
	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	double Actual = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LyraTuner")
	bool bMatches = false;
};

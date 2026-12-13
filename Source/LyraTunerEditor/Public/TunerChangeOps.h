#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerChangeProposal.h"

/** 변경안 생성·적용·확인·저장·되돌리기. 승인은 여기서 하지 않는다. */
namespace LyraTuner
{
	/**
	 * 현재 값을 OldValue로 기록한 변경안을 만든다. 범위 밖이거나 현재 값과 같으면 실패.
	 * SourceIds: 근거 청크 id·문서 id. 기획 문서에 없는 id가 있으면 실패(빈 배열 = 기획자 지정).
	 * 만든 뒤 제원 표 검사 결과(SpecChecks, bSpecWarning)와 Grounding을 채운다. 위반이어도 변경안은 만든다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> ProposeChange(FName StatId, double NewValue, const FString& Reason,
		const TArray<FString>& SourceIds = TArray<FString>());

	/**
	 * Proposed 상태의 변경안을 메모리에 적용한다. 직전에 현재 값을 다시 읽어 OldValue와 다르면
	 * 적용하지 않고 Failed로 바꾼다. 승인 검사를 하지 않으므로 승인 흐름 뒤에서만 호출한다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> ApplyChange(const FGuid& ProposalId);

	/** 현재 값을 다시 읽어 변경안의 NewValue와 비교한다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerVerifyResult, FString> VerifyChange(const FGuid& ProposalId);

	/**
	 * Applied 변경안의 에셋을 리비전 컨트롤로 체크아웃하고 저장한다. 리비전 컨트롤이 꺼져 있으면 실패.
	 * BP가 재컴파일 필요 상태면 먼저 컴파일하고, 컴파일 오류나 값 불일치면 저장하지 않는다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> CheckOutAndSave(const FGuid& ProposalId);

	/**
	 * Applied·Saved 변경안의 Old/New를 뒤집은 새 변경안을 Proposed로 만든다.
	 * 원래 변경안의 Sources id를 이어받아 다시 검사한다(그 사이 문서가 없어졌으면 실패).
	 * 적용·저장은 일반 변경안과 같은 경로(승인 → Apply → CheckOutAndSave)를 거친다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> MakeRevertProposal(const FGuid& ProposalId);

	/** Proposed 변경안을 Rejected로 바꾼다(승인 거부). 값은 바꾸지 않는다. */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> RejectChange(const FGuid& ProposalId);

	/** 보관 중인 변경안. 없으면 unset. */
	LYRATUNEREDITOR_API TOptional<FTunerChangeProposal> FindProposal(const FGuid& ProposalId);
}

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerChangeProposal.h"

struct FTunerStatDesc;

/** 사람 승인을 거쳐 변경안을 적용·저장한다. 승인은 MCP 클라이언트가 아니라 에디터(C++)에서 받는다. */
namespace LyraTuner
{
	/** 변경안을 보여 주고 승인 여부를 돌려준다. */
	using FApprover = TFunction<bool(const FTunerChangeProposal&, const FTunerStatDesc&)>;

	/** 에디터 모달 예/아니오 대화상자로 승인을 받는다. */
	LYRATUNEREDITOR_API bool ShowApprovalDialog(const FTunerChangeProposal& Proposal, const FTunerStatDesc& Desc);

	/**
	 * Proposed 변경안을 승인자에게 보여 준다. 거부하면 Rejected로 바꾸고 실패를 돌려준다.
	 * 승인하면 ApplyChange → CheckOutAndSave. 저장이 실패하면 메모리에는 적용된 채(Applied) 실패를 돌려준다.
	 * Approver는 테스트에서만 바꾼다.
	 */
	LYRATUNEREDITOR_API TValueOrError<FTunerChangeProposal, FString> ApproveAndApply(
		const FGuid& ProposalId, const FApprover& Approver = &ShowApprovalDialog);
}

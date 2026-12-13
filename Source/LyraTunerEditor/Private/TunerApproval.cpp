#include "TunerApproval.h"

#include "Editor.h"
#include "Misc/MessageDialog.h"
#include "TunerChangeOps.h"
#include "TunerPIELive.h"
#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

#define LOCTEXT_NAMESPACE "LyraTunerApproval"

namespace LyraTuner
{
	bool ShowApprovalDialog(const FTunerChangeProposal& Proposal, const FTunerStatDesc& Desc)
	{
		FNumberFormattingOptions Format;
		Format.MinimumFractionalDigits = 2;
		Format.MaximumFractionalDigits = 4;

		const FText Message = FText::Format(
			LOCTEXT("ApprovalMessage",
				"다음 변경을 적용할까요?\n\n"
				"스탯: {0} ({1})\n"
				"값: {2} → {3}\n"
				"안전 범위: {4} ~ {5}\n"
				"이유: {6}\n"
				"적용 후: {7}\n\n"
				"{8}\n"
				"'예'를 누르면 메모리에 적용한 뒤 에셋을 체크아웃하고 저장합니다."),
			Desc.DisplayName,
			FText::FromName(Desc.StatId),
			FText::AsNumber(Proposal.OldValue, &Format),
			FText::AsNumber(Proposal.NewValue, &Format),
			FText::AsNumber(Desc.Min, &Format),
			FText::AsNumber(Desc.Max, &Format),
			Proposal.Reason.IsEmpty() ? LOCTEXT("NoReason", "(없음)") : FText::FromString(Proposal.Reason),
			FText::FromString(DescribePostApply(Desc.PostApply)),
			// 근거(문서 인용 또는 기획자 지정)와 제원 표 검사. 변경안을 만들 때 C++가 채운다.
			FText::FromString(Proposal.Grounding.IsEmpty() ? FString(TEXT("근거: (없음)")) : Proposal.Grounding.TrimEnd()));

		return FMessageDialog::Open(EAppMsgType::YesNo, Message, LOCTEXT("ApprovalTitle", "LyraTuner 변경 승인"))
			== EAppReturnType::Yes;
	}

	TValueOrError<FTunerChangeProposal, FString> ApproveAndApply(const FGuid& ProposalId, const FApprover& Approver)
	{
		TOptional<FTunerChangeProposal> Proposal = FindProposal(ProposalId);
		if (!Proposal.IsSet())
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}
		if (Proposal->State != ETunerProposalState::Proposed)
		{
			return MakeError(FString::Printf(TEXT("Proposal %s is not in Proposed state"), *ProposalId.ToString()));
		}
		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Proposal->StatId);
		if (!Desc)
		{
			return MakeError(FString::Printf(TEXT("Unknown stat: %s"), *Proposal->StatId.ToString()));
		}

		if (!Approver || !Approver(*Proposal, *Desc))
		{
			(void)RejectChange(ProposalId);
			return MakeError(FString::Printf(TEXT("Proposal %s was rejected by the user; nothing changed"), *ProposalId.ToString()));
		}

		TValueOrError<FTunerChangeProposal, FString> Applied = ApplyChange(ProposalId);
		if (Applied.HasError())
		{
			return MakeError(Applied.StealError());
		}

		TValueOrError<FTunerChangeProposal, FString> Saved = CheckOutAndSave(ProposalId);
		if (Saved.HasError())
		{
			return MakeError(FString::Printf(TEXT("Applied in memory but not saved: %s"), *Saved.GetError()));
		}
		FTunerChangeProposal Result = Saved.StealValue();

		// PIE 중이면 이미 장착된 무기(PIE 사본)에도 같은 값을 넣어 재장착 없이 바로 반영한다.
		if (GEditor && GEditor->IsPlaySessionInProgress())
		{
			if (Desc->PostApply == ETunerPostApplyAction::None)
			{
				// 데미지 GE는 명중마다 GE 클래스 기본값으로 사양을 만들므로 에셋(메모리) 값이 다음 명중부터 쓰인다(작업 9 PIE 확인).
				// 반동 프로필은 런타임 subsystem이 커밋마다 다시 읽는다(v0.7 S4 R1, PIE 2차 연사 첫 발 킥 0.312 = 0.24×1.3 확인).
				Result.LiveApplyNote = Desc->AccessorType == TEXT("CombatProfile")
					? TEXT("PIE: 다음 발부터 반영(런타임이 사격 커밋마다 전투 프로필 값을 읽음)")
					: TEXT("PIE: 다음 발부터 반영(명중마다 에셋 값을 읽음)");
				return MakeValue(MoveTemp(Result));
			}
			const TValueOrError<int32, FString> Pushed = PIE::PushToPIEInstances(*Desc, Result.NewValue);
			Result.LiveApplyNote = Pushed.HasError()
				? FString::Printf(TEXT("PIE 즉시 반영 안 함: %s"), *Pushed.GetError())
				: FString::Printf(TEXT("PIE 안 인스턴스 %d개에 즉시 반영"), Pushed.GetValue());
		}
		return MakeValue(MoveTemp(Result));
	}
}

#undef LOCTEXT_NAMESPACE

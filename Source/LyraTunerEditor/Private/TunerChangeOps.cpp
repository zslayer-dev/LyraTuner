#include "TunerChangeOps.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "SourceControlHelpers.h"
#include "TunerGrounding.h"
#include "TunerStatDesc.h"
#include "TunerStatOps.h"
#include "TunerStatRegistry.h"

namespace LyraTuner
{
	namespace
	{
		/** float 프로퍼티를 double로 읽을 때의 오차를 흡수하는 허용치. */
		constexpr double ValueTolerance = 1e-6;

		TMap<FGuid, FTunerChangeProposal>& Proposals()
		{
			static TMap<FGuid, FTunerChangeProposal> Map;
			return Map;
		}

		FString FailAndStore(FTunerChangeProposal& Proposal, const FString& Reason)
		{
			Proposal.State = ETunerProposalState::Failed;
			Proposal.FailReason = Reason;
			return Reason;
		}
	}

	TValueOrError<FTunerChangeProposal, FString> ProposeChange(FName StatId, double NewValue, const FString& Reason, const TArray<FString>& SourceIds)
	{
		// 없는 출처는 다른 검사보다 먼저 거부한다(근거를 지어낸 변경안은 만들지 않음).
		TValueOrError<TArray<FTunerSourceRef>, FString> Sources = Grounding::ResolveSources(SourceIds);
		if (Sources.HasError())
		{
			return MakeError(Sources.StealError());
		}

		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(StatId);
		if (!Desc)
		{
			return MakeError(FString::Printf(TEXT("Unknown stat: %s"), *StatId.ToString()));
		}

		TValueOrError<void, FString> Check = CheckValue(*Desc, NewValue);
		if (Check.HasError())
		{
			return MakeError(Check.StealError());
		}

		TValueOrError<double, FString> Current = ReadStat(StatId);
		if (Current.HasError())
		{
			return MakeError(Current.StealError());
		}
		if (FMath::IsNearlyEqual(Current.GetValue(), NewValue, ValueTolerance))
		{
			return MakeError(FString::Printf(TEXT("%s is already %g"), *StatId.ToString(), NewValue));
		}

		FTunerChangeProposal Proposal;
		Proposal.Id = FGuid::NewGuid();
		Proposal.StatId = StatId;
		Proposal.OldValue = Current.GetValue();
		Proposal.NewValue = NewValue;
		Proposal.Reason = Reason;
		Proposal.State = ETunerProposalState::Proposed;
		Proposal.CreatedAt = FDateTime::Now();
		Proposal.PostApply = Desc->PostApply;
		Proposal.PostApplyNote = DescribePostApply(Desc->PostApply);
		Grounding::FillProposal(Proposal, Sources.StealValue());

		Proposals().Add(Proposal.Id, Proposal);
		return MakeValue(Proposal);
	}

	TValueOrError<FTunerChangeProposal, FString> ApplyChange(const FGuid& ProposalId)
	{
		FTunerChangeProposal* Proposal = Proposals().Find(ProposalId);
		if (!Proposal)
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}
		if (Proposal->State != ETunerProposalState::Proposed)
		{
			return MakeError(FString::Printf(TEXT("Proposal %s is not in Proposed state"), *ProposalId.ToString()));
		}

		// TOCTOU 방지: 제안 이후 값이 바뀌었으면 이 변경안은 무효.
		TValueOrError<double, FString> Current = ReadStat(Proposal->StatId);
		if (Current.HasError())
		{
			return MakeError(FailAndStore(*Proposal, Current.StealError()));
		}
		if (!FMath::IsNearlyEqual(Current.GetValue(), Proposal->OldValue, ValueTolerance))
		{
			return MakeError(FailAndStore(*Proposal, FString::Printf(
				TEXT("%s changed since proposal (expected %g, now %g)"),
				*Proposal->StatId.ToString(), Proposal->OldValue, Current.GetValue())));
		}

		TValueOrError<void, FString> Write = WriteStatInMemory(Proposal->StatId, Proposal->NewValue);
		if (Write.HasError())
		{
			return MakeError(FailAndStore(*Proposal, Write.StealError()));
		}

		Proposal->State = ETunerProposalState::Applied;
		return MakeValue(*Proposal);
	}

	TValueOrError<FTunerVerifyResult, FString> VerifyChange(const FGuid& ProposalId)
	{
		const FTunerChangeProposal* Proposal = Proposals().Find(ProposalId);
		if (!Proposal)
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}

		TValueOrError<double, FString> Current = ReadStat(Proposal->StatId);
		if (Current.HasError())
		{
			return MakeError(Current.StealError());
		}

		FTunerVerifyResult Result;
		Result.ProposalId = ProposalId;
		Result.Expected = Proposal->NewValue;
		Result.Actual = Current.GetValue();
		Result.bMatches = FMath::IsNearlyEqual(Result.Actual, Result.Expected, ValueTolerance);
		return MakeValue(Result);
	}

	TValueOrError<FTunerChangeProposal, FString> CheckOutAndSave(const FGuid& ProposalId)
	{
		FTunerChangeProposal* Proposal = Proposals().Find(ProposalId);
		if (!Proposal)
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}
		if (Proposal->State != ETunerProposalState::Applied)
		{
			return MakeError(FString::Printf(TEXT("Proposal %s is not in Applied state"), *ProposalId.ToString()));
		}
		if (!USourceControlHelpers::IsEnabled())
		{
			return MakeError(FString(TEXT("Revision control is not enabled in the editor")));
		}

		const FTunerStatDesc* Desc = FTunerStatRegistry::Find(Proposal->StatId);
		UObject* Loaded = Desc ? StaticLoadObject(UObject::StaticClass(), nullptr, *Desc->ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
		if (!Loaded)
		{
			return MakeError(FString::Printf(TEXT("Cannot resolve asset for %s"), *Proposal->StatId.ToString()));
		}
		UPackage* Package = Loaded->GetPackage();

		auto VerifyMatches = [&ProposalId]() -> TValueOrError<void, FString>
		{
			TValueOrError<FTunerVerifyResult, FString> Verify = VerifyChange(ProposalId);
			if (Verify.HasError())
			{
				return MakeError(Verify.StealError());
			}
			if (!Verify.GetValue().bMatches)
			{
				return MakeError(FString::Printf(TEXT("Value mismatch before save (expected %g, actual %g)"),
					Verify.GetValue().Expected, Verify.GetValue().Actual));
			}
			return MakeValue();
		};

		TValueOrError<void, FString> Before = VerifyMatches();
		if (Before.HasError())
		{
			return MakeError(Before.StealError());
		}

		// 재컴파일 필요 상태의 BP는 컴파일 후 저장한다. 컴파일 뒤 CDO 값이 유지됐는지 다시 확인.
		// 단, PIE 중에는 컴파일하지 않는다: 재인스턴싱으로 PIE 무기 인스턴스가 바뀌어 사격 어빌리티가 멈춘다(12-05 PIE 확인).
		// 값은 위 VerifyMatches로 이미 확인했고, 컴파일은 다음 컴파일(PIE 시작 등) 때 일어난다.
		UClass* Class = Cast<UClass>(Loaded);
		UBlueprint* Blueprint = Class ? UBlueprint::GetBlueprintFromClass(Class) : nullptr;
		const bool bInPIE = GEditor && GEditor->IsPlaySessionInProgress();
		if (Blueprint && Blueprint->Status == BS_Dirty && !bInPIE)
		{
			FKismetEditorUtilities::CompileBlueprint(Blueprint);
			if (Blueprint->Status == BS_Error)
			{
				return MakeError(FString::Printf(TEXT("Blueprint %s failed to compile; not saved"), *Blueprint->GetName()));
			}
			TValueOrError<void, FString> AfterCompile = VerifyMatches();
			if (AfterCompile.HasError())
			{
				return MakeError(AfterCompile.StealError());
			}
		}

		const FString Filename = USourceControlHelpers::PackageFilename(Package);
		if (!USourceControlHelpers::CheckOutOrAddFile(Filename, /*bSilent*/ true))
		{
			return MakeError(FString::Printf(TEXT("Check out failed: %s"), *Filename));
		}
		if (!UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty*/ false))
		{
			return MakeError(FString::Printf(TEXT("Save failed: %s"), *Package->GetName()));
		}
		if (Package->IsDirty())
		{
			return MakeError(FString::Printf(TEXT("Package still dirty after save: %s"), *Package->GetName()));
		}
		// PIE 중에는 위에서 컴파일을 미뤘으므로 BS_Dirty는 정상(오류 상태만 거부).
		if (Blueprint && ((Blueprint->Status == BS_Dirty && !bInPIE) || Blueprint->Status == BS_Error))
		{
			return MakeError(FString::Printf(TEXT("Blueprint %s status after save is not up to date"), *Blueprint->GetName()));
		}

		Proposal->State = ETunerProposalState::Saved;
		return MakeValue(*Proposal);
	}

	TValueOrError<FTunerChangeProposal, FString> MakeRevertProposal(const FGuid& ProposalId)
	{
		const FTunerChangeProposal* Original = Proposals().Find(ProposalId);
		if (!Original)
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}
		if (Original->State != ETunerProposalState::Applied && Original->State != ETunerProposalState::Saved)
		{
			return MakeError(FString::Printf(TEXT("Proposal %s was not applied; nothing to revert"), *ProposalId.ToString()));
		}

		// 현재 값이 원래 변경안의 NewValue가 아니면 그 사이 다른 변경이 있었으므로 거부.
		TValueOrError<double, FString> Current = ReadStat(Original->StatId);
		if (Current.HasError())
		{
			return MakeError(Current.StealError());
		}
		if (!FMath::IsNearlyEqual(Current.GetValue(), Original->NewValue, ValueTolerance))
		{
			return MakeError(FString::Printf(TEXT("%s changed after proposal %s (expected %g, now %g)"),
				*Original->StatId.ToString(), *ProposalId.ToString(), Original->NewValue, Current.GetValue()));
		}

		const FName StatId = Original->StatId;
		const double RevertTo = Original->OldValue;
		// 승인 대화상자에 그대로 보이므로 사람이 읽을 수 있게: "되돌리기: <원래 이유> (0.70 → 0.65)".
		const FString Arrow = FString::Printf(TEXT("(%.2f → %.2f)"), Original->NewValue, RevertTo);
		const FString Reason = Original->Reason.IsEmpty()
			? FString::Printf(TEXT("되돌리기 %s"), *Arrow)
			: FString::Printf(TEXT("되돌리기: %s %s"), *Original->Reason, *Arrow);
		// 원래 변경안의 근거를 이어받는다. ProposeChange가 다시 검사한다.
		TArray<FString> SourceIds;
		for (const FTunerSourceRef& Source : Original->Sources)
		{
			SourceIds.Add(Source.Id);
		}
		TValueOrError<FTunerChangeProposal, FString> Revert = ProposeChange(StatId, RevertTo, Reason, SourceIds);
		if (Revert.HasError())
		{
			return MakeError(SourceIds.IsEmpty() ? Revert.StealError()
				: FString::Printf(TEXT("Revert proposal failed (sources inherited from %s: %s): %s"),
					*ProposalId.ToString(), *FString::Join(SourceIds, TEXT(", ")), *Revert.GetError()));
		}

		FTunerChangeProposal& Stored = Proposals().FindChecked(Revert.GetValue().Id);
		Stored.RevertOf = ProposalId;
		return MakeValue(Stored);
	}

	TValueOrError<FTunerChangeProposal, FString> RejectChange(const FGuid& ProposalId)
	{
		FTunerChangeProposal* Proposal = Proposals().Find(ProposalId);
		if (!Proposal)
		{
			return MakeError(FString::Printf(TEXT("Unknown proposal: %s"), *ProposalId.ToString()));
		}
		if (Proposal->State != ETunerProposalState::Proposed)
		{
			return MakeError(FString::Printf(TEXT("Proposal %s is not in Proposed state"), *ProposalId.ToString()));
		}
		Proposal->State = ETunerProposalState::Rejected;
		return MakeValue(*Proposal);
	}

	TOptional<FTunerChangeProposal> FindProposal(const FGuid& ProposalId)
	{
		if (const FTunerChangeProposal* Proposal = Proposals().Find(ProposalId))
		{
			return *Proposal;
		}
		return {};
	}
}

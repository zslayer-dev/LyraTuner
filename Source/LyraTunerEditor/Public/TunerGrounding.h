#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "TunerChangeProposal.h"
#include "TunerDesignDocs.h"

/**
 * v0.5 변경안의 근거(출처)와 제원 표 검사. AI 없이 동작한다.
 * - 출처: 에이전트가 넘긴 SourceIds가 기획 문서에 실제로 있는 청크 id·문서 id인지 C++가 확인한다. 없으면 거부.
 *   빈 배열은 "기획자 지정"(숫자를 사람이 직접 줌)으로 표시한다.
 * - 제원 표: 변경 전후 값으로 그 스탯이 바꾸는 지표를 다시 계산해 `specs.json` 목표와 비교한다. 위반이면 경고만 한다.
 *   스탯 -> 지표 대응: 탄퍼짐 스탯 -> SpreadAtShot·MaxSpread·RecoveryTime(시뮬레이터),
 *   데미지 -> ShotsToKill(데미지 모델), 탄창 -> MagazineSize(값 그대로). 그 밖은 "검사 안 함".
 */
namespace LyraTuner::Grounding
{
	/** 출처 id 목록을 확인해 인용과 함께 돌려준다. 비면 빈 배열(문서를 읽지 않음). 없는 id가 하나라도 있으면 오류. 중복은 하나로. */
	LYRATUNEREDITOR_API TValueOrError<TArray<FTunerSourceRef>, FString> ResolveSources(const TArray<FString>& SourceIds);

	/** 주어진 문서 집합으로 확인한다(테스트용으로 문서 집합을 바꿔 끼울 수 있게). */
	LYRATUNEREDITOR_API TValueOrError<TArray<FTunerSourceRef>, FString> ResolveSources(const FTunerDesignDocs& Docs, const TArray<FString>& SourceIds);

	/** 기본 문서(`DesignDocs/specs.json`)로 제원 표 검사. 읽지 못하면 "검사 안 함" 한 줄. */
	LYRATUNEREDITOR_API TArray<FTunerSpecCheck> CheckSpecs(FName StatId, double OldValue, double NewValue);

	/** Docs가 null이면 "검사 안 함" 한 줄. 에셋은 읽기만 한다. */
	LYRATUNEREDITOR_API TArray<FTunerSpecCheck> CheckSpecs(const FTunerDesignDocs* Docs, FName StatId, double OldValue, double NewValue);

	/** 근거·제원 표 요약 문자열(여러 줄). 표·승인 대화상자에 그대로 붙인다. */
	LYRATUNEREDITOR_API FString FormatGrounding(const TArray<FTunerSourceRef>& Sources, const TArray<FTunerSpecCheck>& SpecChecks);

	/** 변경안에 Sources·SpecChecks·bSpecWarning·Grounding을 채운다(제원 표 검사 포함). */
	LYRATUNEREDITOR_API void FillProposal(FTunerChangeProposal& Proposal, TArray<FTunerSourceRef> Sources);

	/** 기본 문서에서 검색한다(MCP SearchDesignDocs). 빈 질의, 제원 표에 없는 무기면 오류. NoMatch면 빈 Hits. */
	LYRATUNEREDITOR_API TValueOrError<FTunerDocSearchResult, FString> SearchDefault(const FString& Query, const FString& WeaponId, int32 TopK);

	/** 제원 표 한 행(MCP GetWeaponSpecSheet). 코드명·별칭·Lyra 무기 이름. 없으면 오류. */
	LYRATUNEREDITOR_API TValueOrError<FTunerWeaponSpec, FString> GetWeaponSpecSheet(const FString& WeaponId);
}

#include "Misc/AutomationTest.h"
#include "Curves/CurveFloat.h"
#include "Editor.h"
#include "TunerReflection.h"
#include "TunerSpreadSim.h"
#include "TunerTargetSearch.h"
#include "TunerTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	/** 무기 인스턴스 CDO의 FRuntimeFloatCurve. 없으면 nullptr. */
	const FRuntimeFloatCurve* FindRuntimeCurve(const FString& InstancePath, const TCHAR* CurveName)
	{
		TValueOrError<UObject*, FString> Owner = LyraTuner::Reflection::LoadTargetObject(InstancePath);
		if (Owner.HasError())
		{
			return nullptr;
		}
		const FStructProperty* Prop = FindFProperty<FStructProperty>(Owner.GetValue()->GetClass(), CurveName);
		return (Prop && Prop->Struct == FRuntimeFloatCurve::StaticStruct())
			? Prop->ContainerPtrToValuePtr<FRuntimeFloatCurve>(Owner.GetValue())
			: nullptr;
	}

	const TCHAR* RifleCoolDown = TEXT("Rifle.CoolDownPerSecond");
}

// 상수 커브 키 스탯: 읽기, 키 1개·ExternalCurve 없음, 메모리 쓰기·시뮬 반영·범위 거부·Undo. 저장하지 않는다.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCurveKeyTest, "LyraTuner.Accessor.CurveKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerCurveKeyTest::RunTest(const FString& Parameters)
{
	struct FCase { const TCHAR* StatId; const TCHAR* Weapon; const TCHAR* Curve; double Expected; };
	const FCase Cases[] =
	{
		{ RifleCoolDown, TEXT("Rifle"), TEXT("HeatToCoolDownPerSecondCurve"), 4.0 },
		{ TEXT("Pistol.CoolDownPerSecond"), TEXT("Pistol"), TEXT("HeatToCoolDownPerSecondCurve"), 10.0 },
		{ TEXT("Pistol.HeatPerShot"), TEXT("Pistol"), TEXT("HeatToHeatPerShotCurve"), 12.0 },
	};
	for (const FCase& Case : Cases)
	{
		TValueOrError<double, FString> Value = LyraTuner::ReadStat(Case.StatId);
		TestTrue(*FString::Printf(TEXT("%s = %g"), Case.StatId, Case.Expected),
			Value.HasValue() && FMath::IsNearlyEqual(Value.GetValue(), Case.Expected, 1.0e-4));
		if (Value.HasError())
		{
			AddError(Value.GetError());
		}

		const FRuntimeFloatCurve* Curve = FindRuntimeCurve(LyraTuner::Spread::GetInstanceClassPath(Case.Weapon), Case.Curve);
		if (TestNotNull(*FString::Printf(TEXT("%s curve"), Case.StatId), Curve))
		{
			TestNull(*FString::Printf(TEXT("%s no ExternalCurve"), Case.StatId), Curve->ExternalCurve.Get());
			TestEqual(*FString::Printf(TEXT("%s single key"), Case.StatId), Curve->GetRichCurveConst()->GetNumKeys(), 1);
		}
	}

	{
		FScopedStatRestore Restore(RifleCoolDown);
		if (!TestTrue(TEXT("Restore guard ready"), Restore.IsValid()))
		{
			return false;
		}

		TValueOrError<void, FString> Write = LyraTuner::WriteStatInMemory(RifleCoolDown, 6.0);
		if (Write.HasError())
		{
			AddError(Write.GetError());
			return false;
		}
		TValueOrError<double, FString> After = LyraTuner::ReadStat(RifleCoolDown);
		TestTrue(TEXT("Read after write 6"), After.HasValue() && FMath::IsNearlyEqual(After.GetValue(), 6.0, 1.0e-4));

		// 시뮬레이터가 읽는 커브에도 반영되는지.
		TValueOrError<FTunerSpreadParams, FString> Params = LyraTuner::Spread::ReadSpreadParams(TEXT("Rifle"));
		TestTrue(TEXT("Sim reads written key"), Params.HasValue()
			&& FMath::IsNearlyEqual(Params.GetValue().HeatToCoolDownPerSecond.GetFirstKey().Value, 6.0f, 1.0e-4f));

		TestTrue(TEXT("Out of range rejected"), LyraTuner::WriteStatInMemory(RifleCoolDown, 11.0).HasError());

		TestTrue(TEXT("UndoTransaction succeeded"), GEditor->UndoTransaction());
		TValueOrError<double, FString> Undone = LyraTuner::ReadStat(RifleCoolDown);
		TestTrue(TEXT("Undo restores 4"), Undone.HasValue() && FMath::IsNearlyEqual(Undone.GetValue(), 4.0, 1.0e-4));
	}

	TValueOrError<double, FString> Final = LyraTuner::ReadStat(RifleCoolDown);
	TestTrue(TEXT("Rifle cooldown back to 4"), Final.HasValue() && FMath::IsNearlyEqual(Final.GetValue(), 4.0, 1.0e-4));
	return true;
}

// 커브 키 스탯으로 목표 탐색: 라이플 회복 시간, 권총 2발째 퍼짐. 여러 키 커브는 거부.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTunerCurveSearchTest, "LyraTuner.TargetSearch.Curve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTunerCurveSearchTest::RunTest(const FString& Parameters)
{
	// 라이플 10발 후 회복 시간 ≤ 1.0s (현재 1.133s, PIE 실측 1.1333s와 같음. 이전 모델 1.32s) → 초당 감소량을 올린다.
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::RecoveryTime;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = 1.0;
		TValueOrError<FTunerSearchResult, FString> R = LyraTuner::Search::SearchStatForTarget(RifleCoolDown, Spec);
		if (TestFalse(TEXT("Rifle recovery search"), R.HasError()))
		{
			const FTunerSearchResult& S = R.GetValue();
			TestEqual(TEXT("Current cooldown 4"), S.CurrentValue, 4.0, 1.0e-4);
			TestEqual(TEXT("Before recovery 1.133s"), S.Before.Value, 68.0 / 60.0, 0.01);
			TestTrue(TEXT("Found"), S.bFound && !S.bAlreadySatisfied);
			TestTrue(TEXT("Cooldown raised"), S.CandidateValue > 4.0);
			TestTrue(TEXT("After passes"), S.After.bPass && S.After.Value <= 1.0);
			AddInfo(FString::Printf(TEXT("Rifle recovery <= 1.0s: cooldown %.2f -> %.2f, %.3fs -> %.3fs, %d sims"),
				S.CurrentValue, S.CandidateValue, S.Before.Value, S.After.Value, S.Evaluations));
		}
		else
		{
			AddError(R.GetError());
		}
	}

	// 권총 2발째 퍼짐을 현재의 80%로 → 발당 heat 증가량을 내린다.
	{
		FTunerTargetSpec Spec;
		Spec.Metric = ETunerSpreadMetric::SpreadAtShot;
		Spec.ShotIndex = 2;
		Spec.Compare = ETunerCompare::LessEqual;
		Spec.Target = 1000.0;
		TValueOrError<FTunerSearchResult, FString> Probe = LyraTuner::Search::SearchStatForTarget(TEXT("Pistol.HeatPerShot"), Spec);
		if (TestFalse(TEXT("Pistol probe"), Probe.HasError()))
		{
			Spec.Target = Probe.GetValue().Before.Value * 0.8;
			TValueOrError<FTunerSearchResult, FString> R = LyraTuner::Search::SearchStatForTarget(TEXT("Pistol.HeatPerShot"), Spec);
			if (TestFalse(TEXT("Pistol search"), R.HasError()))
			{
				const FTunerSearchResult& S = R.GetValue();
				TestTrue(TEXT("Pistol found"), S.bFound && !S.bAlreadySatisfied);
				TestTrue(TEXT("Heat per shot lowered"), S.CandidateValue < 12.0);
				TestTrue(TEXT("Pistol after passes"), S.After.bPass);
				AddInfo(FString::Printf(TEXT("Pistol 2nd shot <= %.3f deg: heat/shot %.2f -> %.2f, %.3f -> %.3f deg"),
					Spec.Target, S.CurrentValue, S.CandidateValue, S.Before.Value, S.After.Value));
			}
		}
	}

	// 라이플 발당 heat 증가 커브는 키 3개 → 거부.
	TValueOrError<FTunerSpreadParams, FString> Rifle = LyraTuner::Spread::ReadSpreadParams(TEXT("Rifle"));
	if (TestFalse(TEXT("Rifle params"), Rifle.HasError()))
	{
		TestTrue(TEXT("Multi-key curve rejected"), LyraTuner::Search::SearchParam(Rifle.GetValue(),
			TEXT("HeatToHeatPerShotCurve.EditorCurveData.Keys[0].Value"), 0.5, 2.0, FTunerTargetSpec()).HasError());
	}

	TValueOrError<double, FString> Now = LyraTuner::ReadStat(RifleCoolDown);
	TestTrue(TEXT("Asset cooldown unchanged 4"), Now.HasValue() && FMath::IsNearlyEqual(Now.GetValue(), 4.0, 1.0e-4));
	return true;
}

#endif

using UnrealBuildTool;

public class LyraTunerEditor : ModuleRules
{
	public LyraTunerEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// v0.7: 공개 헤더 TunerCombatProfileCreate.h가 Runtime 타입(FTunerRecoilParams)을 값으로 들고 있어 Public 의존(S2 리뷰 N7).
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "LyraTunerRuntime" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Engine",
			"UnrealEd",
			"Slate",
			"SlateCore",
			"SourceControl",
			// v0.3 PIE 검증: 입력 주입, 어빌리티 활성화 감지
			"EnhancedInput",
			"GameplayAbilities",
			// 처치 확인 표적 스폰 무적 태그(Gameplay.DamageImmunity) 조회: FGameplayTag::RequestGameplayTag
			"GameplayTags",
			// v0.3 작업 9 처치 확인: 표적 봇 정지(AAIController::GetBrainComponent → StopLogic)
			"AIModule",
			// v0.4 평가: cases.json 읽기, 플러그인 경로(IPluginManager)
			"Json",
			"Projects",
			// v0.4 S2 추적: USTRUCT 인자 → JSON(FJsonObjectConverter)
			"JsonUtilities",
			// v0.6 무기 생성: IAssetTools::AdvancedCopyPackages
			"AssetTools",
		});
	}
}

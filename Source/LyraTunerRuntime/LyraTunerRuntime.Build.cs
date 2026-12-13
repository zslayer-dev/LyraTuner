using UnrealBuildTool;

// v0.7 전투 부품(반동·점사) 런타임 모듈. PIE 클라 월드에서 돌아야 하므로 Runtime 모듈.
// LyraGame에 의존하지 않는다(Lyra 원거리 클래스는 export가 없어 클래스 경로로 찾는다).
public class LyraTunerRuntime : ModuleRules
{
	public LyraTunerRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"GameplayAbilities",
			"GameplayTags",
			// v0.7 S2: 플러그인 경로의 전투 프로필 찾기
			"AssetRegistry",
		});
	}
}

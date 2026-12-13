using UnrealBuildTool;

public class LyraTunerMCP : ModuleRules
{
	public LyraTunerMCP(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"ToolsetRegistry",
			"LyraTunerEditor",
		});
	}
}

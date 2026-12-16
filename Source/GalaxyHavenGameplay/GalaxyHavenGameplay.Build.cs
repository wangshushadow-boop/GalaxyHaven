using UnrealBuildTool;

public class GalaxyHavenGameplay : ModuleRules
{
    public GalaxyHavenGameplay(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GameTools" });
    }
}

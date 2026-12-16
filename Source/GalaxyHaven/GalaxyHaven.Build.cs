using UnrealBuildTool;

public class GalaxyHaven : ModuleRules
{
    public GalaxyHaven(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GalaxyHavenGameplay" });
    }
}

using UnrealBuildTool;

public class GalaxyHavenServer : ModuleRules
{
    public GalaxyHavenServer(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GalaxyHavenGameplay" });
    }
}

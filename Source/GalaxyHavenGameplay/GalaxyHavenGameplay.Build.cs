using UnrealBuildTool;

public class GalaxyHavenGameplay : ModuleRules
{
    public GalaxyHavenGameplay(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new string[] { "GameTools", "GeometryFramework", "GeometryCore" });
        PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../BuildArtifacts/FastNoiseLite"));
    }
}

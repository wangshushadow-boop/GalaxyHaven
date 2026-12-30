using UnrealBuildTool;

public class GalaxyHavenServer : ModuleRules
{
    public GalaxyHavenServer(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "SQLiteCore", "CoreUObject", "Engine", "AIModule", "SmartObjectsModule", "GameplayTags", "GalaxyHavenGameplay"
        });
        PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../BuildArtifacts/Random123/include"));
    }
}

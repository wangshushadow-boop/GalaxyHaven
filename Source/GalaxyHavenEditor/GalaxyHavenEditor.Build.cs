using UnrealBuildTool;

public class GalaxyHavenEditor : ModuleRules
{
    public GalaxyHavenEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "GalaxyHavenGameplay",
            "StateTreeModule", "StateTreeEditorModule", "UnrealEd"
        });
    }
}

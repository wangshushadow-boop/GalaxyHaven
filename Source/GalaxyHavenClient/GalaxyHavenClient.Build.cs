using UnrealBuildTool;

public class GalaxyHavenClient : ModuleRules
{
    public GalaxyHavenClient(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "InputCore", "Slate", "SlateCore", "GalaxyHavenGameplay",
            "GeometryCore", "GeometryFramework", "Json", "ApplicationCore", "RenderCore"
        });
    }
}

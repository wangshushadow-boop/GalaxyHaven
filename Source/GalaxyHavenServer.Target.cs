using UnrealBuildTool;

public class GalaxyHavenServerTarget : TargetRules
{
    public GalaxyHavenServerTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Server;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.AddRange(new string[] { "GalaxyHaven", "GalaxyHavenGameplay", "GalaxyHavenServer" });
    }
}

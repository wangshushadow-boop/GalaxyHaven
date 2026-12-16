using UnrealBuildTool;

public class GalaxyHavenClientTarget : TargetRules
{
    public GalaxyHavenClientTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Client;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.AddRange(new string[] { "GalaxyHaven", "GalaxyHavenGameplay", "GalaxyHavenClient" });
    }
}

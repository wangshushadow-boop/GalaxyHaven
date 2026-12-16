using UnrealBuildTool;

public class GalaxyHavenTarget : TargetRules
{
    public GalaxyHavenTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.AddRange(new string[] { "GalaxyHaven", "GalaxyHavenGameplay", "GalaxyHavenClient", "GalaxyHavenServer" });
    }
}

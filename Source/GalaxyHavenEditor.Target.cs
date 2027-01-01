using UnrealBuildTool;

public class GalaxyHavenEditorTarget : TargetRules
{
    public GalaxyHavenEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.AddRange(new string[] { "GalaxyHaven", "GalaxyHavenGameplay", "GalaxyHavenClient", "GalaxyHavenServer", "GalaxyHavenEditor" });
    }
}

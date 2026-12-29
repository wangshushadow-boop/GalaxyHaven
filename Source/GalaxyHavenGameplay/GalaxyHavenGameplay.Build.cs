using UnrealBuildTool;

public class GalaxyHavenGameplay : ModuleRules
{
    public GalaxyHavenGameplay(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "GameplayAbilities", "GameplayTags", "GameplayTasks", "GeometryCore"
        });
        PrivateDependencyModuleNames.AddRange(new string[] { "GameTools", "NetCore", "GeometryFramework", "StateTreeModule", "Chaos", "ChaosCore", "PhysicsCore" });
        if (Target.bBuildEditor)
            PrivateDependencyModuleNames.Add("StateTreeEditorModule");
        PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../BuildArtifacts/FastNoiseLite"));
        RuntimeDependencies.Add("$(ProjectDir)/Config/DefaultTuning.ini", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/ThirdPartyNotices.txt", StagedFileType.NonUFS);
    }
}

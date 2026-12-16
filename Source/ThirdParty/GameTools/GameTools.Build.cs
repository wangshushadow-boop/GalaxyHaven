using System.IO;
using UnrealBuildTool;

// 只消费当前游戏工程的安装产物，避免把本机源码路径写入项目。
public class GameTools : ModuleRules
{
    public GameTools(ReadOnlyTargetRules Target) : base(Target)
    {
        Type = ModuleType.External;
        if (Target.Platform != UnrealTargetPlatform.Linux)
        {
            throw new BuildException("GalaxyHaven currently supports Linux x86_64. Add a matching GameTools build before enabling other platforms.");
        }

        string Root = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..",
                                                   "BuildArtifacts", "GameTools", "Linux"));
        string Include = Path.Combine(Root, "include");
        string Archive = Path.Combine(Root, "lib", "libGameTools.a");
        if (!Directory.Exists(Include) || !File.Exists(Archive))
        {
            throw new BuildException("Missing GameTools. Run ./Scripts/build.sh tools from GalaxyHaven first.");
        }

        PublicSystemIncludePaths.Add(Include);
        PublicAdditionalLibraries.Add(Archive);
        ExternalDependencies.Add(Archive);
    }
}

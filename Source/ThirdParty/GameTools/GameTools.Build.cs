using System.IO;
using UnrealBuildTool;

// 只消费当前游戏工程的安装产物，避免把本机源码路径写入项目。
public class GameTools : ModuleRules
{
    public GameTools(ReadOnlyTargetRules Target) : base(Target)
    {
        Type = ModuleType.External;
        if ((Target.Platform != UnrealTargetPlatform.Win64 && Target.Platform != UnrealTargetPlatform.Linux)
            || Target.Architecture != UnrealArch.X64)
        {
            throw new BuildException("GameTools supports Win64 and Linux x86_64.");
        }

        string Root = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..",
                                                   "BuildArtifacts", "GameTools", Target.Platform.ToString()));
        string Include = Path.Combine(Root, "include");
        string Archive = Path.Combine(Root, "lib",
            Target.Platform == UnrealTargetPlatform.Win64 ? "GameTools.lib" : "libGameTools.a");
        if (!Directory.Exists(Include) || !File.Exists(Archive))
        {
            throw new BuildException($"Missing GameTools for {Target.Platform}. Run Scripts/workspace.py build tools with Python 3 first.");
        }

        PublicSystemIncludePaths.Add(Include);
        PublicAdditionalLibraries.Add(Archive);
        ExternalDependencies.Add(Archive);
    }
}

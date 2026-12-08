using System.IO;
using UnrealBuildTool;

public class Ttd3dGame : ModuleRules
{
    public Ttd3dGame(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        bEnableExceptions = true;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "InputCore",
            "Slate",
            "SlateCore",
            "UMG",
            "ProceduralMeshComponent",
            "MeshDescription",
            "StaticMeshDescription"
        });

        string RepoSrc = Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../src"));
        PublicIncludePaths.Add(RepoSrc);

        string OpenTTDSrc = Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../third_party/openttd/src"));
        PublicIncludePaths.Add(OpenTTDSrc);
    }
}

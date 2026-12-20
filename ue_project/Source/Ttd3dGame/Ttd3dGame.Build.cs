using System.IO;
using UnrealBuildTool;

public class Ttd3dGame : ModuleRules
{
    public Ttd3dGame(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        bEnableExceptions = true;
        // Presentation adapters include standalone source files with private
        // helpers; preserving translation-unit boundaries avoids collisions
        // when Unreal merges their anonymous namespaces into unity files.
        bUseUnity = false;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "ApplicationCore",
            "CoreUObject",
            "Engine",
            "InputCore",
            "Slate",
            "SlateCore",
            "ImageWrapper",
            "UMG",
            "ProceduralMeshComponent",
            "MeshDescription",
            "StaticMeshDescription"
        });

        string RepoSrc = Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../src"));
        PublicIncludePaths.Add(RepoSrc);
    }
}

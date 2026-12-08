using System.IO;
using UnrealBuildTool;

public class Ttd3dSim : ModuleRules
{
    public Ttd3dSim(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "ProceduralMeshComponent"
        });

        string RepoRoot = Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../../.."));
        PublicIncludePaths.Add(Path.Combine(RepoRoot, "src"));

        string BuildDir = Path.Combine(RepoRoot, "build");
        PublicAdditionalLibraries.Add(Path.Combine(BuildDir, "sim_core.lib"));
        PublicAdditionalLibraries.Add(Path.Combine(BuildDir, "presentation_3d.lib"));
    }
}

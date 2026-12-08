using UnrealBuildTool;

/** Local diagnostic game target with a separate executable from Ttd3dGame. */
public class Ttd3dGameDiagTarget : TargetRules
{
    public Ttd3dGameDiagTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V5;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
        ExtraModuleNames.Add("Ttd3dGame");
    }
}

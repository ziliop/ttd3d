using UnrealBuildTool;

public class Ttd3dGameTarget : TargetRules
{
    public Ttd3dGameTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V5;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
        ExtraModuleNames.Add("Ttd3dGame");
    }
}

using UnrealBuildTool;

public class Ttd3dGameEditorTarget : TargetRules
{
    public Ttd3dGameEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V5;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
        ExtraModuleNames.Add("Ttd3dGame");
    }
}

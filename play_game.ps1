$ErrorActionPreference = "Stop"

$ueExe = "D:\Program Files\Epic Games\UE_5.6\Engine\Binaries\Win64\UnrealEditor.exe"
$uproject = Join-Path $PSScriptRoot "ue_project\Ttd3dGame.uproject"

if (-not (Test-Path $ueExe)) {
    throw "UnrealEditor.exe not found at: $ueExe"
}
if (-not (Test-Path $uproject)) {
    throw "Project file not found at: $uproject"
}

Write-Host "Launching TTD3D in Unreal Engine 5.6..."
& $ueExe $uproject -game -windowed -ResX=1600 -ResY=900

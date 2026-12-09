$ErrorActionPreference = "Stop"

$workspaceRoot = $PSScriptRoot
$engineRoot = "D:\Program Files\Epic Games\UE_5.6\Engine"
$buildTarget = Join-Path $engineRoot "Build\BatchFiles\Build.bat"
$runUat = Join-Path $engineRoot "Build\BatchFiles\RunUAT.bat"
$project = Join-Path $workspaceRoot "ue_project\Ttd3dGame.uproject"
$nativeBuild = Join-Path $workspaceRoot "tools\build_openttd_windows.ps1"
$nativeRuntime = Join-Path $workspaceRoot "build\openttd-runtime\Release"
$installedBaseSet = "D:\Program Files\OpenTTD\baseset"
$archive = Join-Path $workspaceRoot "dist\Windows"
$nativePackage = Join-Path $archive "OpenTTD"

foreach ($required in @($buildTarget, $runUat, $project, $nativeBuild)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required packaging input not found: $required" }
}

& $nativeBuild
if ($LASTEXITCODE -ne 0) { throw "OpenTTD helper build failed with exit code $LASTEXITCODE" }
if (-not (Test-Path -LiteralPath (Join-Path $nativeRuntime "openttd.exe"))) {
    throw "OpenTTD helper build did not produce $(Join-Path $nativeRuntime 'openttd.exe')"
}

& $buildTarget Ttd3dGame Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw "Unreal game build failed with exit code $LASTEXITCODE" }

& $runUat BuildCookRun `
    "-project=$project" -noP4 -platform=Win64 -clientconfig=Development `
    -noBuild -cook -stage -pak -archive "-archivedirectory=$archive" -utf8output
if ($LASTEXITCODE -ne 0) { throw "Unreal packaging failed with exit code $LASTEXITCODE" }

New-Item -ItemType Directory -Path $nativePackage -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $nativeRuntime "openttd.exe") -Destination $nativePackage -Force
foreach ($contentFolder in @("lang", "ai", "game")) {
    $source = Join-Path $nativeRuntime $contentFolder
    if (Test-Path -LiteralPath $source) {
        $destination = Join-Path $nativePackage $contentFolder
        New-Item -ItemType Directory -Path $destination -Force | Out-Null
        Get-ChildItem -LiteralPath $source -Force | Copy-Item -Destination $destination -Recurse -Force
    }
}
if (Test-Path -LiteralPath $installedBaseSet) {
    $baseSetDestination = Join-Path $nativePackage "baseset"
    New-Item -ItemType Directory -Path $baseSetDestination -Force | Out-Null
    Get-ChildItem -LiteralPath $installedBaseSet -Force | Copy-Item -Destination $baseSetDestination -Recurse -Force
} else {
    Write-Warning "No local OpenTTD base set found at $installedBaseSet. The packaged helper will need base-set files from its normal user data path."
}

Write-Host "Packaged TTD3D and its matching OpenTTD runtime to $archive"

$ErrorActionPreference = "Stop"

$workspaceRoot = $PSScriptRoot
$primaryWorkspace = $workspaceRoot
if (Test-Path -LiteralPath (Join-Path $workspaceRoot ".git")) {
    $worktrees = & git.exe -C $workspaceRoot worktree list --porcelain
    if ($LASTEXITCODE -ne 0) { throw "Could not resolve the primary TTD3D checkout." }
    $primaryEntry = $worktrees | Where-Object { $_.StartsWith("worktree ") } | Select-Object -First 1
    if (-not $primaryEntry) { throw "Git did not report a primary TTD3D checkout." }
    $primaryWorkspace = (Resolve-Path -LiteralPath ($primaryEntry.Substring("worktree ".Length))).Path
}

$engineRoot = "D:\Program Files\Epic Games\UE_5.6\Engine"
$buildTarget = Join-Path $engineRoot "Build\BatchFiles\Build.bat"
$runUat = Join-Path $engineRoot "Build\BatchFiles\RunUAT.bat"
$unrealEditor = Join-Path $engineRoot "Binaries\Win64\UnrealEditor.exe"
$project = Join-Path $workspaceRoot "ue_project\Ttd3dGame.uproject"
$nativeBuild = Join-Path $workspaceRoot "tools\build_openttd_windows.ps1"
$nativeRuntime = Join-Path $workspaceRoot "build\openttd-runtime\Release"
$installedBaseSet = "D:\Program Files\OpenTTD\baseset"
$archiveRoot = Join-Path $workspaceRoot "build\windows-package"
$archive = Join-Path $archiveRoot "Windows"
$nativePackage = Join-Path $archive "OpenTTD"
$publishRoot = Join-Path $primaryWorkspace "dist"
$runtime = Join-Path $publishRoot "Windows"
$requiredFiles = @(
    "Ttd3dGame.exe",
    "Ttd3dGame\Binaries\Win64\Ttd3dGame.exe",
    "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak",
    "OpenTTD\openttd.exe"
)

foreach ($required in @($buildTarget, $runUat, $unrealEditor, $project, $nativeBuild)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required packaging input not found: $required" }
}

& $nativeBuild
if ($LASTEXITCODE -ne 0) { throw "OpenTTD helper build failed with exit code $LASTEXITCODE" }
if (-not (Test-Path -LiteralPath (Join-Path $nativeRuntime "openttd.exe"))) {
    throw "OpenTTD helper build did not produce $(Join-Path $nativeRuntime 'openttd.exe')"
}

& $buildTarget Ttd3dGame Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw "Unreal game build failed with exit code $LASTEXITCODE" }

& $buildTarget Ttd3dGameEditor Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw "Unreal editor build failed with exit code $LASTEXITCODE" }

& $runUat BuildCookRun `
    "-project=$project" -noP4 -platform=Win64 -clientconfig=Development `
    -noBuild -cook -stage -pak -archive "-archivedirectory=$archiveRoot" `
    "-unrealexe=$unrealEditor" -utf8output -unattended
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

foreach ($file in $requiredFiles) {
    $required = Join-Path $archive $file
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "The staged Windows package is missing $required"
    }
}

# Publish from any worktree to the primary checkout's existing executable paths.
# Local Saved content is kept in place, including project settings and save files.
New-Item -ItemType Directory -Path $publishRoot -Force | Out-Null
$publishLockPath = Join-Path $publishRoot ".windows-package.lock"
try {
    $publishLock = [System.IO.File]::Open($publishLockPath, 'OpenOrCreate', 'ReadWrite', 'None')
} catch [System.IO.IOException] {
    throw "Could not lock the package publication at $runtime. $($_.Exception.Message)"
}
try {
    $runtimeExecutables = $requiredFiles | Where-Object { $_.EndsWith(".exe") } |
        ForEach-Object { Join-Path $runtime $_ }
    $runningRuntime = Get-Process -Name Ttd3dGame, openttd -ErrorAction SilentlyContinue |
        Where-Object { $runtimeExecutables -contains $_.Path }
    if ($runningRuntime) {
        throw "Close the running TTD3D package and its OpenTTD helper at $runtime before publishing an update."
    }

    & robocopy.exe $archive $runtime /E /R:2 /W:1 /NFL /NDL /NP /XD Saved /XF openttd.cfg private.cfg secrets.cfg windows.cfg
    if ($LASTEXITCODE -ge 8) { throw "Windows package publication failed with Robocopy exit code $LASTEXITCODE." }

    foreach ($file in $requiredFiles) {
        $sourceHash = (Get-FileHash -LiteralPath (Join-Path $archive $file) -Algorithm SHA256).Hash
        $runtimeHash = (Get-FileHash -LiteralPath (Join-Path $runtime $file) -Algorithm SHA256).Hash
        if ($sourceHash -ne $runtimeHash) { throw "Windows package validation failed for $file at $runtime." }
    }
} finally {
    $publishLock.Dispose()
}
Write-Host "Launch the Windows package from $(Join-Path $runtime 'Ttd3dGame.exe')"
exit 0

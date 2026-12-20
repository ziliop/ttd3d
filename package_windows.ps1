[CmdletBinding()]
param(
    [ValidateSet("Development", "Shipping")]
    [string]$Configuration = "Development",
    [string]$FixedLauncherPath
)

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
$packagePublisher = Join-Path $workspaceRoot "tools\publish_windows_package.ps1"
$packageHelpers = Join-Path $workspaceRoot "tools\windows_package_helpers.ps1"
$primaryProtocolHeader = Join-Path $workspaceRoot "src\ttd3d_bridge_protocol.h"
$vendorProtocolHeader = Join-Path $workspaceRoot "third_party\openttd\src\ttd3d_bridge_protocol.h"
$nativeRuntime = Join-Path $workspaceRoot "build\openttd-runtime\Release"
$installedBaseSet = "D:\Program Files\OpenTTD\baseset"
$archiveBaseRoot = Join-Path $workspaceRoot "build\windows-package"
$publishRoot = Join-Path $primaryWorkspace "dist"
$runtime = Join-Path $publishRoot "Windows"

foreach ($required in @($buildTarget, $runUat, $unrealEditor, $project, $nativeBuild, $packagePublisher, $packageHelpers, $primaryProtocolHeader, $vendorProtocolHeader)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required packaging input not found: $required" }
}
. $packageHelpers

$approvedFixedLauncher = $null
if ($Configuration -eq "Shipping") {
    $approvedFixedLauncher = Assert-ApprovedFixedLauncher -FixedLauncherPath $FixedLauncherPath
} elseif (-not [string]::IsNullOrWhiteSpace($FixedLauncherPath)) {
    throw "-FixedLauncherPath is only supported with -Configuration Shipping."
}

$requiredFiles = Get-WindowsPackageRequiredFiles -Configuration $Configuration

& $packagePublisher -Archive (Join-Path $archiveBaseRoot "Windows") -PublishRoot $publishRoot -RequiredFiles $requiredFiles -RecoverOnly

& $nativeBuild
if ($LASTEXITCODE -ne 0) { throw "OpenTTD helper build failed with exit code $LASTEXITCODE" }
if (-not (Test-Path -LiteralPath (Join-Path $nativeRuntime "openttd.exe"))) {
    throw "OpenTTD helper build did not produce $(Join-Path $nativeRuntime 'openttd.exe')"
}

& $buildTarget Ttd3dGame Win64 $Configuration "-Project=$project" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw "Unreal game build failed with exit code $LASTEXITCODE" }

& $buildTarget Ttd3dGameEditor Win64 Development "-Project=$project" -WaitMutex
if ($LASTEXITCODE -ne 0) { throw "Unreal editor build failed with exit code $LASTEXITCODE" }

$archiveStage = New-WindowsPackageArchiveStage -ArchiveBaseRoot $archiveBaseRoot
$archiveRoot = $archiveStage.StageRoot
$archive = $archiveStage.Archive
$nativePackage = $archiveStage.NativePackage

$uatArgs = Get-WindowsPackageUatArguments `
    -ProjectPath $project `
    -ArchiveDirectory $archive `
    -UnrealEditorPath $unrealEditor `
    -Configuration $Configuration
& $runUat @uatArgs
if ($LASTEXITCODE -ne 0) { throw "Unreal packaging failed with exit code $LASTEXITCODE" }

if ($Configuration -eq "Shipping") {
    [void](Normalize-ShippingWindowsPackageArchive `
        -ArchiveBaseRoot $archiveStage.ArchiveBaseRoot `
        -StageRoot $archiveStage.StageRoot `
        -ArchiveRoot $archive `
        -FixedLauncherPath $approvedFixedLauncher.Path)
}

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

$uiIconsSource = Join-Path $workspaceRoot "ue_project\Content\UI\Icons"
if (Test-Path -LiteralPath $uiIconsSource) {
    $uiIconsDest = Join-Path $archive "Ttd3dGame\Content\UI\Icons"
    New-Item -ItemType Directory -Path $uiIconsDest -Force | Out-Null
    Get-ChildItem -LiteralPath $uiIconsSource -Filter "*.png" -Force | Copy-Item -Destination $uiIconsDest -Force
}

$nativeProtocol = Get-NativeBridgeProtocolVersion `
    -PrimaryHeaderPath $primaryProtocolHeader `
    -VendorHeaderPath $vendorProtocolHeader
$sourceCommit = Get-PackageSourceCommit -WorkspaceRoot $workspaceRoot
$manifestResult = Write-WindowsPackageManifest `
    -ArchiveRoot $archive `
    -SourceCommit $sourceCommit `
    -NativeProtocol $nativeProtocol `
    -Configuration $Configuration `
    -RequiredFiles $requiredFiles
$publishRequiredFiles = Get-WindowsPackagePublishRequiredFiles `
    -Manifest $manifestResult.Manifest `
    -ManifestRelativePath $manifestResult.RelativePath

& $packagePublisher -Archive $archive -PublishRoot $publishRoot -RequiredFiles $publishRequiredFiles
Write-Host "Launch the Windows package from $(Join-Path $runtime 'Ttd3dGame.exe')"
exit 0

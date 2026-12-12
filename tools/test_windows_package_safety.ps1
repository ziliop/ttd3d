Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$helpersPath = Join-Path $PSScriptRoot "windows_package_helpers.ps1"
$packageScriptPath = Join-Path $repoRoot "package_windows.ps1"
$publishScriptPath = Join-Path $PSScriptRoot "publish_windows_package.ps1"

. $helpersPath

$script:Passed = 0
$script:Failed = 0

function Assert-True {
    param(
        [bool]$Condition,
        [string]$Message
    )
    if (-not $Condition) {
        throw "Assertion failed: $Message"
    }
}

function Assert-Equal {
    param(
        $Expected,
        $Actual,
        [string]$Message
    )
    if ($Expected -ne $Actual) {
        throw "Assertion failed: $Message (expected '$Expected', actual '$Actual')"
    }
}

function Assert-Throws {
    param(
        [scriptblock]$Action,
        [string]$ExpectedPattern,
        [string]$Message
    )
    $threw = $false
    $errorMessage = ""
    try {
        & $Action
    } catch {
        $threw = $true
        $errorMessage = $_.Exception.Message
    }
    if (-not $threw) {
        throw "Assertion failed: $Message (expected an exception, but none was thrown)"
    }
    if ($ExpectedPattern -and ($errorMessage -notmatch $ExpectedPattern)) {
        throw "Assertion failed: $Message (exception '$errorMessage' did not match '$ExpectedPattern')"
    }
}

function Invoke-Test {
    param(
        [string]$Name,
        [scriptblock]$Body
    )
    try {
        & $Body
        $script:Passed++
        Write-Host "[PASS] $Name"
    } catch {
        $script:Failed++
        Write-Host "[FAIL] $Name :: $($_.Exception.Message)"
    }
}

$fakeRuntime = "C:\FakePrimary\dist\Windows"
$defaultRequiredFiles = @(
    "Ttd3dGame.exe",
    "Ttd3dGame\Binaries\Win64\Ttd3dGame.exe",
    "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak",
    "OpenTTD\openttd.exe"
)

Invoke-Test "D2: allocates unique per-build staging dirs without deleting existing archives" {
    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-test-" + [Guid]::NewGuid().ToString("N"))
    $fakeArchiveBase = Join-Path $tempRoot "build\windows-package"
    $legacyArchive = Join-Path $fakeArchiveBase "Windows"
    $existingStage = Join-Path $fakeArchiveBase "stage-existing"
    $stage1 = $stage2 = $null
    try {
        New-Item -ItemType Directory -Path $legacyArchive -Force | Out-Null
        New-Item -ItemType Directory -Path $existingStage -Force | Out-Null

        $stage1 = New-WindowsPackageArchiveStage -ArchiveBaseRoot $fakeArchiveBase
        $stage2 = New-WindowsPackageArchiveStage -ArchiveBaseRoot $fakeArchiveBase

        Assert-True (Test-Path -LiteralPath $stage1.StageRoot -PathType Container) "stage1 root should exist"
        Assert-True (Test-Path -LiteralPath $stage2.StageRoot -PathType Container) "stage2 root should exist"
        Assert-True ($stage1.StageRoot -ne $stage2.StageRoot) "consecutive stages must be unique"
        Assert-True (Test-PathUnderDirectory -CandidatePath $stage1.StageRoot -DirectoryPath $fakeArchiveBase) "stage1 must be under archive base"
        Assert-True (Test-PathUnderDirectory -CandidatePath $stage2.StageRoot -DirectoryPath $fakeArchiveBase) "stage2 must be under archive base"
        Assert-Equal (Join-Path $stage1.StageRoot "Windows") $stage1.Archive "stage1 archive path"
        Assert-Equal (Join-Path $stage1.Archive "OpenTTD") $stage1.NativePackage "stage1 native package path"
        Assert-True (-not (Test-Path -LiteralPath $stage1.Archive)) "stage1 Windows subdir should start absent"
        Assert-True (Test-Path -LiteralPath $legacyArchive -PathType Container) "existing legacy Windows archive must not be deleted"
        Assert-True (Test-Path -LiteralPath $existingStage -PathType Container) "existing stage dir must not be deleted"
    } finally {
        # Only remove the empty directories created by this fixture.
        $paths = @($legacyArchive, $existingStage)
        foreach ($stage in @($stage1, $stage2)) {
            if ($null -ne $stage) { $paths += $stage.StageRoot }
        }
        foreach ($path in ($paths + @($fakeArchiveBase, (Join-Path $tempRoot 'build'), $tempRoot))) {
            if ($path -ne $tempRoot -and -not (Test-PathUnderDirectory $path $tempRoot)) {
                throw "Unexpected test path: $path"
            }
            if ([IO.Directory]::Exists($path)) { [IO.Directory]::Delete($path, $false) }
        }
    }
}

Invoke-Test "D4: canonical path normalization and directory-boundary enforcement" {
    Assert-Equal "C:\FakePrimary\dist\Windows" (Get-CanonicalWindowsPath -Path "C:/FakePrimary/dist/Windows/") "slash and trailing separator"
    Assert-Equal "C:\FakePrimary\dist\Windows" (Get-CanonicalWindowsPath -Path "\\?\C:\FakePrimary\dist\Windows\") "extended-length prefix"
    Assert-Equal "C:\FakePrimary\dist\Windows" (Get-CanonicalWindowsPath -Path "Microsoft.PowerShell.Core\FileSystem::C:\FakePrimary\dist\Windows\") "provider prefix"
    Assert-Equal "C:\FakePrimary\dist\WindowsBackup\Ttd3dGame.exe" (Get-CanonicalWindowsPath -Path "C:\FakePrimary\dist\Windows\..\WindowsBackup\Ttd3dGame.exe") "dot-dot canonicalization"

    Assert-True (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\Windows\Ttd3dGame.exe" -DirectoryPath $fakeRuntime) "direct child"
    Assert-True (Test-PathUnderDirectory -CandidatePath "c:\fakeprimary\dist\windows\ttd3dgame\binaries\win64\TTD3DGAME-WIN64-SHIPPING.EXE" -DirectoryPath $fakeRuntime) "case-insensitive nested Shipping exe"
    Assert-True (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\Windows\OpenTTD\..\Ttd3dGame.exe" -DirectoryPath $fakeRuntime) "internal dot-dot stays inside runtime"
    Assert-True (-not (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\WindowsBackup\Ttd3dGame.exe" -DirectoryPath $fakeRuntime)) "sibling prefix must not match"
    Assert-True (-not (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\Windows2\OpenTTD\openttd.exe" -DirectoryPath $fakeRuntime)) "sibling suffix must not match"
    Assert-True (-not (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\Windows\..\WindowsBackup\Ttd3dGame.exe" -DirectoryPath $fakeRuntime)) "escaped dot-dot must not match"
    Assert-True (-not (Test-PathUnderDirectory -CandidatePath "C:\FakePrimary\dist\Windows" -DirectoryPath $fakeRuntime)) "runtime dir itself is not a child exe"
}

Invoke-Test "D4: detects legacy required executables with case-insensitive .EXE matching" {
    $mockProcesses = @(
        [PSCustomObject]@{
            Name           = "openttd.exe"
            ProcessId      = 1001
            ExecutablePath = "c:\fakeprimary\dist\windows\openttd\OPENTTD.EXE"
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles @("Ttd3dGame.EXE", "OpenTTD\OPENTTD.EXE") `
        -Processes $mockProcesses

    Assert-Equal 2 $result.RequiredExecutables.Count "case-insensitive .EXE filter"
    Assert-Equal 1 $result.BlockingProcesses.Count "should block matching required exe"
    Assert-Equal "RequiredExecutable" $result.BlockingProcesses[0].MatchReason "legacy required exe reason"

    Assert-Throws -Action {
        Assert-WindowsRuntimeClosed `
            -RuntimeRoot $fakeRuntime `
            -RequiredFiles @("Ttd3dGame.EXE", "OpenTTD\OPENTTD.EXE") `
            -Processes $mockProcesses
    } -ExpectedPattern "Close the running TTD3D package" -Message "Assert-WindowsRuntimeClosed should throw on required exe"
}

Invoke-Test "D4: detects Shipping-suffixed executable under canonical runtime" {
    $mockProcesses = @(
        [PSCustomObject]@{
            Name           = "Ttd3dGame-Win64-Shipping.exe"
            ProcessId      = 2002
            ExecutablePath = "C:/FakePrimary/dist/Windows/Ttd3dGame/Binaries/Win64/Ttd3dGame-Win64-Shipping.exe"
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles $defaultRequiredFiles `
        -Processes $mockProcesses

    Assert-Equal 1 $result.BlockingProcesses.Count "Shipping exe must be detected"
    Assert-Equal "RuntimeDirectory" $result.BlockingProcesses[0].MatchReason "detected via canonical runtime directory"

    Assert-Throws -Action {
        Assert-WindowsRuntimeClosed -RuntimeRoot $fakeRuntime -RequiredFiles $defaultRequiredFiles -Processes $mockProcesses
    } -ExpectedPattern "Ttd3dGame-Win64-Shipping\.exe" -Message "Assert-WindowsRuntimeClosed should name Shipping exe"
}

Invoke-Test "D4: detects nested helper executable regardless of process name" {
    $mockProcesses = @(
        [PSCustomObject]@{
            Name           = "CrashReportClient.exe"
            ProcessId      = 3003
            ExecutablePath = "C:\FakePrimary\dist\Windows\Engine\Binaries\Win64\CrashReportClient.exe"
        },
        [PSCustomObject]@{
            Name           = "custom_helper.exe"
            ProcessId      = 3004
            ExecutablePath = "c:\fakeprimary\dist\windows\openttd\tools\nested\custom_helper.exe"
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles $defaultRequiredFiles `
        -Processes $mockProcesses

    Assert-Equal 2 $result.BlockingProcesses.Count "all nested helpers under runtime must be detected"
    Assert-Throws -Action {
        Assert-WindowsRuntimeClosed -RuntimeRoot $fakeRuntime -RequiredFiles $defaultRequiredFiles -Processes $mockProcesses
    } -ExpectedPattern "CrashReportClient\.exe" -Message "Assert-WindowsRuntimeClosed should block nested helpers"
}

Invoke-Test "D4: ignores sibling directories, unrelated paths, and unrelated system processes" {
    $mockProcesses = @(
        [PSCustomObject]@{
            Name           = "Ttd3dGame.exe"
            ProcessId      = 4001
            ExecutablePath = "C:\FakePrimary\dist\WindowsBackup\Ttd3dGame.exe"
        },
        [PSCustomObject]@{
            Name           = "Ttd3dGame-Win64-Shipping.exe"
            ProcessId      = 4002
            ExecutablePath = "C:\FakePrimary\dist\Windows\..\Windows2\Ttd3dGame-Win64-Shipping.exe"
        },
        [PSCustomObject]@{
            Name           = "openttd.exe"
            ProcessId      = 4003
            ExecutablePath = "D:\Program Files\OpenTTD\openttd.exe"
        },
        [PSCustomObject]@{
            Name           = "svchost.exe"
            ProcessId      = 4004
            ExecutablePath = $null
        },
        [PSCustomObject]@{
            Name           = "System"
            ProcessId      = 4
            ExecutablePath = ""
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles $defaultRequiredFiles `
        -Processes $mockProcesses

    Assert-Equal 0 $result.BlockingProcesses.Count "no false positives for sibling/unrelated paths"
    Assert-Equal 0 $result.UnverifiableProcesses.Count "system processes with null path must be ignored"
    Assert-WindowsRuntimeClosed -RuntimeRoot $fakeRuntime -RequiredFiles $defaultRequiredFiles -Processes $mockProcesses
}

Invoke-Test "D4: fails closed when known package or Shipping process has unreadable ExecutablePath" {
    $mockProcesses = @(
        [PSCustomObject]@{
            Name           = "Ttd3dGame-Win64-Shipping.exe"
            ProcessId      = 5005
            ExecutablePath = $null
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles $defaultRequiredFiles `
        -Processes $mockProcesses

    Assert-Equal 0 $result.BlockingProcesses.Count "unreadable path goes to UnverifiableProcesses"
    Assert-Equal 1 $result.UnverifiableProcesses.Count "known Shipping process with null path must fail closed"
    Assert-Throws -Action {
        Assert-WindowsRuntimeClosed -RuntimeRoot $fakeRuntime -RequiredFiles $defaultRequiredFiles -Processes $mockProcesses
    } -ExpectedPattern "Could not verify the executable path" -Message "Assert-WindowsRuntimeClosed must fail closed on unreadable known exe"
}

Invoke-Test "D4: supports Get-Process shaped objects (ProcessName/Id/Path)" {
    $mockProcesses = @(
        [PSCustomObject]@{
            ProcessName = "Ttd3dGame-Win64-Shipping"
            Id          = 6006
            Path        = "C:\FakePrimary\dist\Windows\Ttd3dGame\Binaries\Win64\Ttd3dGame-Win64-Shipping.exe"
        }
    )
    $result = Find-RunningRuntimeProcesses `
        -RuntimeRoot $fakeRuntime `
        -RequiredFiles $defaultRequiredFiles `
        -Processes $mockProcesses

    Assert-Equal 1 $result.BlockingProcesses.Count "Get-Process shaped object must be detected"
    Assert-Equal 6006 $result.BlockingProcesses[0].ProcessId "Id property mapped to ProcessId"
}

Invoke-Test "Static integrity: scripts parse cleanly and retain all required protections" {
    foreach ($scriptFile in @($helpersPath, $packageScriptPath, $publishScriptPath)) {
        $tokens = $null
        $errors = $null
        [void][System.Management.Automation.Language.Parser]::ParseFile($scriptFile, [ref]$tokens, [ref]$errors)
        Assert-Equal 0 $errors.Count "parse errors in $scriptFile"
    }

    $packageText = Get-Content -LiteralPath $packageScriptPath -Raw
    Assert-True ($packageText -match 'New-WindowsPackageArchiveStage') "package_windows.ps1 must allocate unique stage"
    Assert-True ($packageText -match 'build\\windows-package') "package_windows.ps1 must stage under build\windows-package"
    Assert-True ($packageText -notmatch 'Remove-Item|Directory\]::Delete') "package_windows.ps1 must never delete existing archives"
    Assert-True ($packageText -match '-RecoverOnly') "package_windows.ps1 must retain recovery step"

    $publishText = Get-Content -LiteralPath $publishScriptPath -Raw
    Assert-True ($publishText -match 'Assert-WindowsRuntimeClosed\s+-RuntimeRoot\s+\$runtime\s+-RequiredFiles\s+\$requiredFiles') "publish_windows_package.ps1 must delegate to Assert-WindowsRuntimeClosed"
    Assert-True ($publishText -match '\.windows-package\.lock') "publish_windows_package.ps1 must retain lock protection"
    Assert-True ($publishText -match '\.windows-package\.previous') "publish_windows_package.ps1 must retain recovery protection"
    Assert-True ($publishText -match "'Saved'" -and $publishText -match "'openttd\.cfg'") "publish_windows_package.ps1 must retain save/config protection"
    $assertCalls = ([regex]::Matches($publishText, '(?m)^\s*Assert-RuntimeClosed\s*$')).Count
    Assert-Equal 2 $assertCalls "publish_windows_package.ps1 must keep both pre-stage and pre-swap Assert-RuntimeClosed checks"
}

Write-Host ""
Write-Host ("Summary: {0} passed, {1} failed" -f $script:Passed, $script:Failed)
if ($script:Failed -gt 0) {
    exit 1
}
exit 0

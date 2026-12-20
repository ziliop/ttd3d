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

function Remove-ExplicitFixturePaths {
    param(
        [Parameter(Mandatory)][string]$TempRoot,
        [string[]]$Files = @(),
        [string[]]$Directories = @()
    )

    $canonicalSystemTemp = Get-CanonicalWindowsPath -Path ([System.IO.Path]::GetTempPath())
    $canonicalTempRoot = Get-CanonicalWindowsPath -Path $TempRoot
    if (-not (Test-PathUnderDirectory -CandidatePath $canonicalTempRoot -DirectoryPath $canonicalSystemTemp)) {
        throw "Refusing to clean fixture root outside system temp: $canonicalTempRoot"
    }
    $leafName = Split-Path -Leaf $canonicalTempRoot
    if (-not $leafName.StartsWith("ttd3d-pkg-", [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to clean unexpected fixture root name: $canonicalTempRoot"
    }

    foreach ($file in $Files) {
        if ([string]::IsNullOrWhiteSpace($file)) { continue }
        $canonicalFile = Get-CanonicalWindowsPath -Path $file
        if (-not (Test-PathUnderDirectory -CandidatePath $canonicalFile -DirectoryPath $canonicalTempRoot)) {
            throw "Refusing to delete fixture file outside temp root: $canonicalFile"
        }
        if ([System.IO.File]::Exists($canonicalFile)) {
            [System.IO.File]::Delete($canonicalFile)
        }
    }

    $dirSet = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $orderedDirs = [System.Collections.Generic.List[string]]::new()
    foreach ($dir in (@($Directories) + @($canonicalTempRoot))) {
        if ([string]::IsNullOrWhiteSpace($dir)) { continue }
        $canonicalDir = Get-CanonicalWindowsPath -Path $dir
        if ($canonicalDir -ne $canonicalTempRoot -and -not (Test-PathUnderDirectory -CandidatePath $canonicalDir -DirectoryPath $canonicalTempRoot)) {
            throw "Refusing to delete fixture directory outside temp root: $canonicalDir"
        }
        if ($dirSet.Add($canonicalDir)) {
            $orderedDirs.Add($canonicalDir)
        }
    }

    foreach ($dir in ($orderedDirs | Sort-Object -Property Length -Descending)) {
        if ([System.IO.Directory]::Exists($dir)) {
            [System.IO.Directory]::Delete($dir, $false)
        }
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

Invoke-Test "Manifest: reads matching nativeProtocol from real and dummy headers and rejects mismatch" {
    $realPrimary = Join-Path $repoRoot "src\ttd3d_bridge_protocol.h"
    $realVendor = Join-Path $repoRoot "third_party\openttd\src\ttd3d_bridge_protocol.h"
    $realVersion = Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $realPrimary -VendorHeaderPath $realVendor
    Assert-True ($realVersion -is [int] -and $realVersion -gt 0) "real protocol headers must yield positive integer"

    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-proto-test-" + [Guid]::NewGuid().ToString("N"))
    $headerA = Join-Path $tempRoot "primary.h"
    $headerB = Join-Path $tempRoot "vendor.h"
    $headerMismatch = Join-Path $tempRoot "mismatch.h"
    $headerInvalid = Join-Path $tempRoot "invalid.h"
    $headerDuplicate = Join-Path $tempRoot "duplicate.h"
    $headerMissing = Join-Path $tempRoot "missing.h"
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        New-Item -ItemType Directory -Path $tempRoot -Force | Out-Null
        [System.IO.File]::WriteAllText($headerA, "namespace Ttd3dBridge {`ninline constexpr uint32_t VERSION = 204;`n}`n", $utf8NoBom)
        [System.IO.File]::WriteAllText($headerB, "namespace Ttd3dBridge {`ninline constexpr uint32_t VERSION = 204;`n}`n", $utf8NoBom)
        [System.IO.File]::WriteAllText($headerMismatch, "namespace Ttd3dBridge {`ninline constexpr uint32_t VERSION = 205;`n}`n", $utf8NoBom)
        [System.IO.File]::WriteAllText($headerInvalid, "namespace Ttd3dBridge {`ninline constexpr uint32_t OTHER = 204;`n}`n", $utf8NoBom)
        [System.IO.File]::WriteAllText($headerDuplicate, "inline constexpr uint32_t VERSION = 204;`ninline constexpr uint32_t VERSION = 204;`n", $utf8NoBom)

        $dummyVersion = Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $headerA -VendorHeaderPath $headerB
        Assert-Equal 204 $dummyVersion "matching dummy protocol headers"

        Assert-Throws -Action {
            Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $headerA -VendorHeaderPath $headerMismatch
        } -ExpectedPattern "mismatch" -Message "must reject mismatched protocol versions"

        Assert-Throws -Action {
            Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $headerInvalid -VendorHeaderPath $headerB
        } -ExpectedPattern "Expected exactly one" -Message "must reject header without VERSION"

        Assert-Throws -Action {
            Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $headerDuplicate -VendorHeaderPath $headerB
        } -ExpectedPattern "Expected exactly one" -Message "must reject header with duplicate VERSION"

        Assert-Throws -Action {
            Get-NativeBridgeProtocolVersion -PrimaryHeaderPath $headerMissing -VendorHeaderPath $headerB
        } -ExpectedPattern "not found" -Message "must reject missing protocol header"
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($headerA, $headerB, $headerMismatch, $headerInvalid, $headerDuplicate)
    }
}

Invoke-Test "Manifest: resolves valid 40-char sourceCommit from workspace" {
    $commit = Get-PackageSourceCommit -WorkspaceRoot $repoRoot
    Assert-True ($commit -cmatch '^[0-9a-f]{40}$') "sourceCommit must be 40 lowercase hex chars"
}

Invoke-Test "Manifest: generates deterministic UTF-8 manifest with relative paths, no duplicates, and no secrets" {
    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-manifest-test-" + [Guid]::NewGuid().ToString("N"))
    $archiveDir = Join-Path $tempRoot "Windows"
    $binDir = Join-Path $archiveDir "Ttd3dGame\Binaries\Win64"
    $paksDir = Join-Path $archiveDir "Ttd3dGame\Content\Paks"
    $paksSubDir = Join-Path $paksDir "Subdir"
    $savedDir = Join-Path $archiveDir "Ttd3dGame\Saved\SaveGames"
    $openTtdDir = Join-Path $archiveDir "OpenTTD"
    $createdDirs = @(
        $archiveDir,
        (Join-Path $archiveDir "Ttd3dGame"),
        (Join-Path $archiveDir "Ttd3dGame\Binaries"),
        $binDir,
        (Join-Path $archiveDir "Ttd3dGame\Content"),
        $paksDir,
        $paksSubDir,
        (Join-Path $archiveDir "Ttd3dGame\Saved"),
        $savedDir,
        $openTtdDir
    )
    $fixtureFiles = [ordered]@{
        "Ttd3dGame.exe"                                 = "launcher-dummy-bytes"
        "Ttd3dGame\Binaries\Win64\Ttd3dGame.exe"        = "game-exe-dummy-bytes"
        "OpenTTD\openttd.exe"                           = "openttd-dummy-bytes"
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak"  = "main-pak-dummy-bytes"
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.ucas" = "main-ucas-dummy-bytes"
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.utoc" = "main-utoc-dummy-bytes"
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.sig"  = "main-sig-dummy-bytes"
        "Ttd3dGame\Content\Paks\Subdir\chunk0.ucas"     = "sub-ucas-dummy-bytes"
        "Ttd3dGame\Content\Paks\Subdir\chunk0.utoc"     = "sub-utoc-dummy-bytes"
        "Ttd3dGame\Content\Paks\notes.txt"              = "non-container-notes"
        "Ttd3dGame\Saved\SaveGames\player.sav"          = "private-save-data"
        "OpenTTD\openttd.cfg"                           = "user-config-data"
        "OpenTTD\private.cfg"                           = "private-config-data"
        "OpenTTD\secrets.cfg"                           = "secret-token-value"
        "OpenTTD\windows.cfg"                           = "window-layout-data"
    }
    $createdFiles = [System.Collections.Generic.List[string]]::new()
    $manifestPath = Join-Path $archiveDir "TTD3D-package-manifest.json"
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        foreach ($dir in $createdDirs) {
            New-Item -ItemType Directory -Path $dir -Force | Out-Null
        }
        foreach ($entry in $fixtureFiles.GetEnumerator()) {
            $fullPath = Join-Path $archiveDir $entry.Key
            [System.IO.File]::WriteAllText($fullPath, $entry.Value, $utf8NoBom)
            $createdFiles.Add($fullPath)
        }
        $createdFiles.Add($manifestPath)

        $aliasedRequiredFiles = @(
            $defaultRequiredFiles + @(
                "./Ttd3dGame/Content/Paks/Ttd3dGame-Windows.pak",
                "ttd3dgame\content\paks\TTD3DGAME-WINDOWS.PAK",
                "OpenTTD/openttd.exe"
            )
        )
        $dummyCommit = "0123456789abcdef0123456789abcdef01234567"

        $first = Write-WindowsPackageManifest `
            -ArchiveRoot $archiveDir `
            -SourceCommit $dummyCommit `
            -NativeProtocol 166 `
            -Configuration "Development" `
            -RequiredFiles $aliasedRequiredFiles

        Assert-Equal $manifestPath $first.ManifestPath "manifest output path"
        Assert-Equal "TTD3D-package-manifest.json" $first.RelativePath "manifest relative path"

        $bytes1 = [System.IO.File]::ReadAllBytes($manifestPath)
        Assert-True ($bytes1.Length -gt 0) "manifest must not be empty"
        Assert-True (-not ($bytes1.Length -ge 3 -and $bytes1[0] -eq 0xEF -and $bytes1[1] -eq 0xBB -and $bytes1[2] -eq 0xBF)) "manifest must be UTF-8 without BOM"
        $strictUtf8 = [System.Text.UTF8Encoding]::new($false, $true)
        $rawJson1 = $strictUtf8.GetString($bytes1)

        # Regenerating on unchanged archive must be byte-identical.
        $second = Write-WindowsPackageManifest `
            -ArchiveRoot $archiveDir `
            -SourceCommit $dummyCommit `
            -NativeProtocol 166 `
            -Configuration "Development" `
            -RequiredFiles $defaultRequiredFiles
        $bytes2 = [System.IO.File]::ReadAllBytes($second.ManifestPath)
        Assert-Equal $bytes1.Length $bytes2.Length "regenerated manifest byte length must match"
        for ($i = 0; $i -lt $bytes1.Length; $i++) {
            if ($bytes1[$i] -ne $bytes2[$i]) {
                throw "Regenerated manifest differed at byte offset $i"
            }
        }

        $parsed = $rawJson1 | ConvertFrom-Json
        Assert-Equal $dummyCommit $parsed.sourceCommit "sourceCommit field"
        Assert-Equal 166 ([int]$parsed.nativeProtocol) "nativeProtocol field"
        Assert-Equal "Development" $parsed.configuration "configuration field"

        $expectedPaths = @(
            "OpenTTD/openttd.exe",
            "Ttd3dGame.exe",
            "Ttd3dGame/Binaries/Win64/Ttd3dGame.exe",
            "Ttd3dGame/Content/Paks/Subdir/chunk0.ucas",
            "Ttd3dGame/Content/Paks/Subdir/chunk0.utoc",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.pak",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.sig",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.ucas",
            "Ttd3dGame/Content/Paks/Ttd3dGame-Windows.utoc"
        )
        $actualPaths = @($parsed.artifacts | ForEach-Object { [string]$_.path })
        Assert-Equal $expectedPaths.Count $actualPaths.Count "artifact count must exclude decoys and deduplicate aliases"
        for ($i = 0; $i -lt $expectedPaths.Count; $i++) {
            Assert-Equal $expectedPaths[$i] $actualPaths[$i] "deterministic sorted relative path at index $i"
            Assert-True (-not $actualPaths[$i].Contains('\')) "manifest path must use forward slashes"
            Assert-True (-not $actualPaths[$i].Contains(':')) "manifest path must be relative without drive"
            $expectedHash = Get-FileSha256Hex -Path (Join-Path $archiveDir ($actualPaths[$i].Replace('/', '\')))
            Assert-Equal $expectedHash $parsed.artifacts[$i].sha256 "sha256 for $($actualPaths[$i])"
        }

        foreach ($forbidden in @("notes.txt", "player.sav", "openttd.cfg", "private.cfg", "secrets.cfg", "windows.cfg", "TTD3D-package-manifest.json", $tempRoot)) {
            Assert-True ($rawJson1.IndexOf($forbidden, [System.StringComparison]::OrdinalIgnoreCase) -lt 0) "manifest must not contain $forbidden"
        }

        $publishRequired = Get-WindowsPackagePublishRequiredFiles -Manifest $first.Manifest -ManifestRelativePath $first.RelativePath
        Assert-Equal ($expectedPaths.Count + 1) $publishRequired.Count "publish requiredFiles must include every artifact plus manifest"
        Assert-True ($publishRequired -contains "TTD3D-package-manifest.json") "publish requiredFiles must include manifest"
        Assert-True ($publishRequired -contains "Ttd3dGame\Content\Paks\Subdir\chunk0.ucas") "publish requiredFiles must include nested cooked containers"
        $uniquePublish = @($publishRequired | Select-Object -Unique)
        Assert-Equal $publishRequired.Count $uniquePublish.Count "publish requiredFiles must not contain duplicates"
        $verified = @{}
        foreach ($file in $publishRequired) {
            $verified[$file] = Get-FileSha256Hex -Path (Join-Path $archiveDir $file)
        }
        Assert-WindowsPackageManifestHashes $manifestPath $verified
        $chunk = 'Ttd3dGame\Content\Paks\Subdir\chunk0.ucas'
        [IO.File]::WriteAllText((Join-Path $archiveDir $chunk), 'changed after manifest generation')
        $verified[$chunk] = Get-FileSha256Hex -Path (Join-Path $archiveDir $chunk)
        Assert-Throws -Action {
            Assert-WindowsPackageManifestHashes $manifestPath $verified
        } -ExpectedPattern 'manifest mismatch' -Message 'a changed container must prevent the runtime swap'
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($createdFiles) `
            -Directories $createdDirs
    }
}

Invoke-Test "Manifest: rejects missing required artifacts and escaping or rooted paths" {
    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-manifest-err-" + [Guid]::NewGuid().ToString("N"))
    $archiveDir = Join-Path $tempRoot "Windows"
    $binDir = Join-Path $archiveDir "Ttd3dGame\Binaries\Win64"
    $paksDir = Join-Path $archiveDir "Ttd3dGame\Content\Paks"
    $createdDirs = @(
        $archiveDir,
        (Join-Path $archiveDir "Ttd3dGame"),
        (Join-Path $archiveDir "Ttd3dGame\Binaries"),
        $binDir,
        (Join-Path $archiveDir "Ttd3dGame\Content"),
        $paksDir
    )
    $launcher = Join-Path $archiveDir "Ttd3dGame.exe"
    $gameExe = Join-Path $binDir "Ttd3dGame.exe"
    $pak = Join-Path $paksDir "Ttd3dGame-Windows.pak"
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        foreach ($dir in $createdDirs) {
            New-Item -ItemType Directory -Path $dir -Force | Out-Null
        }
        [System.IO.File]::WriteAllText($launcher, "a", $utf8NoBom)
        [System.IO.File]::WriteAllText($gameExe, "b", $utf8NoBom)
        [System.IO.File]::WriteAllText($pak, "c", $utf8NoBom)

        Assert-Throws -Action {
            Write-WindowsPackageManifest `
                -ArchiveRoot $archiveDir `
                -SourceCommit "0123456789abcdef0123456789abcdef01234567" `
                -NativeProtocol 166 `
                -Configuration "Development" `
                -RequiredFiles $defaultRequiredFiles
        } -ExpectedPattern "missing" -Message "must reject missing OpenTTD\openttd.exe"

        Assert-Throws -Action {
            Write-WindowsPackageManifest `
                -ArchiveRoot $archiveDir `
                -SourceCommit "0123456789abcdef0123456789abcdef01234567" `
                -NativeProtocol 166 `
                -Configuration "Development" `
                -RequiredFiles @("..\escape.exe")
        } -ExpectedPattern "escapes" -Message "must reject parent-directory traversal"

        Assert-Throws -Action {
            Write-WindowsPackageManifest `
                -ArchiveRoot $archiveDir `
                -SourceCommit "0123456789abcdef0123456789abcdef01234567" `
                -NativeProtocol 166 `
                -Configuration "Development" `
                -RequiredFiles @("C:\Windows\System32\cmd.exe")
        } -ExpectedPattern "relative" -Message "must reject rooted required file path"
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($launcher, $gameExe, $pak) `
            -Directories $createdDirs
    }
}

Invoke-Test "Shipping: approves exact launcher hash and rejects missing or unapproved launchers" {
    Assert-Equal "F912E83910D485F627C590535FB174A445D94B529D64A55D180C2A6BC96FA96D" (Get-ApprovedFixedLauncherSha256) "approved fixed launcher SHA-256 constant"

    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-launcher-test-" + [Guid]::NewGuid().ToString("N"))
    $goodLauncher = Join-Path $tempRoot "good-launcher.exe"
    $badLauncher = Join-Path $tempRoot "bad-launcher.exe"
    $missingLauncher = Join-Path $tempRoot "missing-launcher.exe"
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        New-Item -ItemType Directory -Path $tempRoot -Force | Out-Null
        [System.IO.File]::WriteAllText($goodLauncher, "synthetic-approved-fixed-launcher", $utf8NoBom)
        [System.IO.File]::WriteAllText($badLauncher, "synthetic-unapproved-launcher", $utf8NoBom)
        $goodHash = Get-FileSha256Hex -Path $goodLauncher

        $approved = Assert-ApprovedFixedLauncher -FixedLauncherPath $goodLauncher -ExpectedSha256 $goodHash
        Assert-Equal (Get-CanonicalWindowsPath -Path $goodLauncher) $approved.Path "approved launcher canonical path"
        Assert-Equal $goodHash $approved.Sha256 "approved launcher hash"

        Assert-Throws -Action {
            Assert-ApprovedFixedLauncher -FixedLauncherPath ""
        } -ExpectedPattern "requires an explicit -FixedLauncherPath" -Message "must reject empty fixed launcher path"

        Assert-Throws -Action {
            Assert-ApprovedFixedLauncher -FixedLauncherPath $missingLauncher
        } -ExpectedPattern "not found" -Message "must reject missing fixed launcher"

        Assert-Throws -Action {
            Assert-ApprovedFixedLauncher -FixedLauncherPath $badLauncher -ExpectedSha256 $goodHash
        } -ExpectedPattern "Unapproved fixed launcher" -Message "must reject unapproved fixed launcher hash"

        Assert-Throws -Action {
            Assert-ApprovedFixedLauncher -FixedLauncherPath $goodLauncher
        } -ExpectedPattern "Unapproved fixed launcher" -Message "synthetic file must not match production approved hash"
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($goodLauncher, $badLauncher)
    }
}

Invoke-Test "Shipping: preserves Development defaults and builds expected Shipping UAT arguments and required files" {
    $devRequired = Get-WindowsPackageRequiredFiles
    Assert-Equal 4 $devRequired.Count "Development required file count"
    Assert-True ($devRequired -contains "Ttd3dGame.exe") "Development requires root launcher"
    Assert-True ($devRequired -contains "Ttd3dGame\Binaries\Win64\Ttd3dGame.exe") "Development requires Win64 game exe"
    Assert-True ($devRequired -contains "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak") "Development requires pak"
    Assert-True ($devRequired -contains "OpenTTD\openttd.exe") "Development requires openttd helper"

    $shipRequired = Get-WindowsPackageRequiredFiles -Configuration Shipping
    Assert-Equal 8 $shipRequired.Count "Shipping required file count"
    foreach ($expected in @(
        "Ttd3dGame.exe",
        "Ttd3dGame\Binaries\Win64\Ttd3dGame.exe",
        "OpenTTD\openttd.exe",
        "Ttd3dGame\Content\Paks\global.ucas",
        "Ttd3dGame\Content\Paks\global.utoc",
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak",
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.ucas",
        "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.utoc"
    )) {
        Assert-True ($shipRequired -contains $expected) "Shipping requires $expected"
    }

    $devUat = Get-WindowsPackageUatArguments `
        -ProjectPath "C:\Fake\ue_project\Ttd3dGame.uproject" `
        -ArchiveDirectory "C:\Fake\build\windows-package\stage-1" `
        -UnrealEditorPath "D:\Program Files\Epic Games\UE_5.6\Engine\Binaries\Win64\UnrealEditor.exe"
    Assert-True ($devUat -contains "-clientconfig=Development") "Development UAT clientconfig"
    Assert-True ($devUat -contains "-noBuild") "Development UAT keeps -noBuild"
    Assert-True (-not ($devUat -contains "-iostore")) "Development UAT omits -iostore"
    Assert-True (-not ($devUat -contains "-build")) "Development UAT omits -build"

    $shipUat = Get-WindowsPackageUatArguments `
        -ProjectPath "C:\Fake\ue_project\Ttd3dGame.uproject" `
        -ArchiveDirectory "C:\Fake\build\windows-package\stage-1" `
        -UnrealEditorPath "D:\Program Files\Epic Games\UE_5.6\Engine\Binaries\Win64\UnrealEditor.exe" `
        -Configuration Shipping
    foreach ($flag in @(
        "BuildCookRun",
        "-project=C:\Fake\ue_project\Ttd3dGame.uproject",
        "-noP4",
        "-platform=Win64",
        "-clientconfig=Shipping",
        "-build",
        "-cook",
        "-stage",
        "-pak",
        "-iostore",
        "-archive",
        "-archivedirectory=C:\Fake\build\windows-package\stage-1",
        "-unrealexe=D:\Program Files\Epic Games\UE_5.6\Engine\Binaries\Win64\UnrealEditor.exe",
        "-utf8output",
        "-unattended"
    )) {
        Assert-True ($shipUat -contains $flag) "Shipping UAT includes $flag"
    }
    Assert-True (-not ($shipUat -contains "-noBuild")) "Shipping UAT omits -noBuild"
}

Invoke-Test "Shipping: normalizes fresh private archive, verifies before/after hashes, and generates Shipping manifest" {
    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-ship-ok-" + [Guid]::NewGuid().ToString("N"))
    $archiveBase = Join-Path $tempRoot "build\windows-package"
    $launcherDir = Join-Path $tempRoot "approved"
    $fixedLauncher = Join-Path $launcherDir "Ttd3dGame.exe"
    $stage = $null
    $createdDirs = [System.Collections.Generic.List[string]]::new()
    $createdFiles = [System.Collections.Generic.List[string]]::new()
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        New-Item -ItemType Directory -Path $launcherDir -Force | Out-Null
        $createdDirs.Add($launcherDir)
        $createdDirs.Add((Join-Path $tempRoot "build"))
        $createdDirs.Add($archiveBase)

        [System.IO.File]::WriteAllText($fixedLauncher, "synthetic-verified-fixed-launcher-bytes", $utf8NoBom)
        $createdFiles.Add($fixedLauncher)
        $fixedHash = Get-FileSha256Hex -Path $fixedLauncher

        $stage = New-WindowsPackageArchiveStage -ArchiveBaseRoot $archiveBase
        $createdDirs.Add($stage.StageRoot)
        $archiveDir = $stage.Archive
        $binDir = Join-Path $archiveDir "Ttd3dGame\Binaries\Win64"
        $paksDir = Join-Path $archiveDir "Ttd3dGame\Content\Paks"
        $openTtdDir = $stage.NativePackage
        foreach ($dir in @(
            $archiveDir,
            (Join-Path $archiveDir "Ttd3dGame"),
            (Join-Path $archiveDir "Ttd3dGame\Binaries"),
            $binDir,
            (Join-Path $archiveDir "Ttd3dGame\Content"),
            $paksDir,
            $openTtdDir
        )) {
            New-Item -ItemType Directory -Path $dir -Force | Out-Null
            $createdDirs.Add($dir)
        }

        $uatLauncherPath = Join-Path $archiveDir "Ttd3dGame.exe"
        $shippingExePath = Join-Path $binDir "Ttd3dGame-Win64-Shipping.exe"
        $normalizedExePath = Join-Path $binDir "Ttd3dGame.exe"
        $helperDllPath = Join-Path $binDir "D3D12Core.dll"
        $openTtdExePath = Join-Path $openTtdDir "openttd.exe"
        $containerFiles = [ordered]@{
            "Ttd3dGame\Content\Paks\global.ucas"            = "synthetic-global-ucas"
            "Ttd3dGame\Content\Paks\global.utoc"            = "synthetic-global-utoc"
            "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.pak"  = "synthetic-main-pak"
            "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.ucas" = "synthetic-main-ucas"
            "Ttd3dGame\Content\Paks\Ttd3dGame-Windows.utoc" = "synthetic-main-utoc"
        }

        [System.IO.File]::WriteAllText($uatLauncherPath, "synthetic-uat-root-launcher", $utf8NoBom)
        [System.IO.File]::WriteAllText($shippingExePath, "synthetic-shipping-game-exe", $utf8NoBom)
        [System.IO.File]::WriteAllText($helperDllPath, "synthetic-dll", $utf8NoBom)
        [System.IO.File]::WriteAllText($openTtdExePath, "synthetic-openttd-exe", $utf8NoBom)
        $createdFiles.Add($uatLauncherPath)
        $createdFiles.Add($shippingExePath)
        $createdFiles.Add($normalizedExePath)
        $createdFiles.Add($helperDllPath)
        $createdFiles.Add($openTtdExePath)
        foreach ($entry in $containerFiles.GetEnumerator()) {
            $fullPath = Join-Path $archiveDir $entry.Key
            [System.IO.File]::WriteAllText($fullPath, $entry.Value, $utf8NoBom)
            $createdFiles.Add($fullPath)
        }

        $uatHashBefore = Get-FileSha256Hex -Path $uatLauncherPath
        $shipHashBefore = Get-FileSha256Hex -Path $shippingExePath

        $result = Normalize-ShippingWindowsPackageArchive `
            -ArchiveBaseRoot $stage.ArchiveBaseRoot `
            -StageRoot $stage.StageRoot `
            -ArchiveRoot $stage.Archive `
            -FixedLauncherPath $fixedLauncher `
            -ExpectedFixedLauncherSha256 $fixedHash

        Assert-True (-not (Test-Path -LiteralPath $shippingExePath)) "Shipping-suffixed exe must be renamed away"
        Assert-True (Test-Path -LiteralPath $normalizedExePath -PathType Leaf) "normalized Win64 Ttd3dGame.exe must exist"
        Assert-Equal $shipHashBefore $result.ShippingGameExeSha256Before "before shipping exe hash"
        Assert-Equal $shipHashBefore $result.NormalizedGameExeSha256After "after normalized exe hash must match"
        Assert-Equal $shipHashBefore (Get-FileSha256Hex -Path $normalizedExePath) "disk normalized exe hash"
        Assert-Equal $uatHashBefore $result.UatRootLauncherSha256Before "before UAT launcher hash"
        Assert-Equal $fixedHash $result.RootLauncherSha256After "after root launcher hash must match fixed launcher"
        Assert-Equal $fixedHash (Get-FileSha256Hex -Path $uatLauncherPath) "disk root launcher hash"
        Assert-Equal $fixedHash (Get-FileSha256Hex -Path $fixedLauncher) "fixed launcher source must remain unchanged"
        Assert-Equal 5 $result.ContainerHashes.Count "all 5 Shipping containers verified"

        $manifestResult = Write-WindowsPackageManifest `
            -ArchiveRoot $archiveDir `
            -SourceCommit "0123456789abcdef0123456789abcdef01234567" `
            -NativeProtocol 168 `
            -Configuration "Shipping" `
            -RequiredFiles (Get-WindowsPackageRequiredFiles -Configuration Shipping)
        $createdFiles.Add($manifestResult.ManifestPath)

        Assert-Equal "Shipping" $manifestResult.Manifest.configuration "manifest configuration must be Shipping"
        $manifestByPath = @{}
        foreach ($artifact in $manifestResult.Manifest.artifacts) {
            $manifestByPath[$artifact.path] = $artifact.sha256
        }
        Assert-Equal $fixedHash $manifestByPath["Ttd3dGame.exe"] "manifest records fixed launcher hash"
        Assert-Equal $shipHashBefore $manifestByPath["Ttd3dGame/Binaries/Win64/Ttd3dGame.exe"] "manifest records normalized Shipping exe hash"
        Assert-True ($manifestByPath.ContainsKey("Ttd3dGame/Content/Paks/global.ucas")) "manifest includes global.ucas"
        Assert-True ($manifestByPath.ContainsKey("Ttd3dGame/Content/Paks/global.utoc")) "manifest includes global.utoc"
        Assert-True ($manifestByPath.ContainsKey("Ttd3dGame/Content/Paks/Ttd3dGame-Windows.pak")) "manifest includes main pak"
        Assert-True ($manifestByPath.ContainsKey("Ttd3dGame/Content/Paks/Ttd3dGame-Windows.ucas")) "manifest includes main ucas"
        Assert-True ($manifestByPath.ContainsKey("Ttd3dGame/Content/Paks/Ttd3dGame-Windows.utoc")) "manifest includes main utoc"
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($createdFiles) `
            -Directories @($createdDirs)
    }
}

Invoke-Test "Shipping: refuses non-private archives, ambiguous layouts, missing containers, and unapproved launchers without mutation" {
    $tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ttd3d-pkg-ship-err-" + [Guid]::NewGuid().ToString("N"))
    $archiveBase = Join-Path $tempRoot "build\windows-package"
    $legacyStage = Join-Path $archiveBase "legacy"
    $legacyArchive = Join-Path $legacyStage "Windows"
    $launcherDir = Join-Path $tempRoot "approved"
    $fixedLauncher = Join-Path $launcherDir "Ttd3dGame.exe"
    $stage = $null
    $createdDirs = [System.Collections.Generic.List[string]]::new()
    $createdFiles = [System.Collections.Generic.List[string]]::new()
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    try {
        foreach ($dir in @((Join-Path $tempRoot "build"), $archiveBase, $legacyStage, $legacyArchive, $launcherDir)) {
            New-Item -ItemType Directory -Path $dir -Force | Out-Null
            $createdDirs.Add($dir)
        }
        [System.IO.File]::WriteAllText($fixedLauncher, "synthetic-approved-launcher", $utf8NoBom)
        $createdFiles.Add($fixedLauncher)
        $fixedHash = Get-FileSha256Hex -Path $fixedLauncher

        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $archiveBase `
                -StageRoot $legacyStage `
                -ArchiveRoot $legacyArchive `
                -FixedLauncherPath $fixedLauncher `
                -ExpectedFixedLauncherSha256 $fixedHash
        } -ExpectedPattern "fresh private staging directory" -Message "must refuse non-stage-* directory"

        $stage = New-WindowsPackageArchiveStage -ArchiveBaseRoot $archiveBase
        $createdDirs.Add($stage.StageRoot)
        $archiveDir = $stage.Archive
        $binDir = Join-Path $archiveDir "Ttd3dGame\Binaries\Win64"
        $paksDir = Join-Path $archiveDir "Ttd3dGame\Content\Paks"
        foreach ($dir in @(
            $archiveDir,
            (Join-Path $archiveDir "Ttd3dGame"),
            (Join-Path $archiveDir "Ttd3dGame\Binaries"),
            $binDir,
            (Join-Path $archiveDir "Ttd3dGame\Content"),
            $paksDir
        )) {
            New-Item -ItemType Directory -Path $dir -Force | Out-Null
            $createdDirs.Add($dir)
        }

        $rootLauncher = Join-Path $archiveDir "Ttd3dGame.exe"
        $shippingExe = Join-Path $binDir "Ttd3dGame-Win64-Shipping.exe"
        $ambiguousWin64Exe = Join-Path $binDir "Ttd3dGame.exe"
        $ambiguousRootExe = Join-Path $archiveDir "Ttd3dGame-Win64-Shipping.exe"
        $globalUcas = Join-Path $paksDir "global.ucas"
        $globalUtoc = Join-Path $paksDir "global.utoc"
        $mainPak = Join-Path $paksDir "Ttd3dGame-Windows.pak"
        $mainUcas = Join-Path $paksDir "Ttd3dGame-Windows.ucas"
        $mainUtoc = Join-Path $paksDir "Ttd3dGame-Windows.utoc"

        [System.IO.File]::WriteAllText($rootLauncher, "uat-root-launcher", $utf8NoBom)
        [System.IO.File]::WriteAllText($shippingExe, "shipping-exe-bytes", $utf8NoBom)
        [System.IO.File]::WriteAllText($globalUcas, "g-ucas", $utf8NoBom)
        [System.IO.File]::WriteAllText($mainPak, "m-pak", $utf8NoBom)
        [System.IO.File]::WriteAllText($mainUcas, "m-ucas", $utf8NoBom)
        [System.IO.File]::WriteAllText($mainUtoc, "m-utoc", $utf8NoBom)
        foreach ($f in @($rootLauncher, $shippingExe, $ambiguousWin64Exe, $ambiguousRootExe, $globalUcas, $globalUtoc, $mainPak, $mainUcas, $mainUtoc)) {
            $createdFiles.Add($f)
        }
        $uatRootHash = Get-FileSha256Hex -Path $rootLauncher

        # Missing global.utoc must fail before any rename or launcher overwrite.
        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $stage.ArchiveBaseRoot `
                -StageRoot $stage.StageRoot `
                -ArchiveRoot $stage.Archive `
                -FixedLauncherPath $fixedLauncher `
                -ExpectedFixedLauncherSha256 $fixedHash
        } -ExpectedPattern "global\.utoc" -Message "must reject missing global.utoc"
        Assert-True (Test-Path -LiteralPath $shippingExe -PathType Leaf) "missing container must not rename Shipping exe"
        Assert-Equal $uatRootHash (Get-FileSha256Hex -Path $rootLauncher) "missing container must not overwrite root launcher"

        [System.IO.File]::WriteAllText($globalUtoc, "g-utoc", $utf8NoBom)

        # Ambiguous Win64 layout (both Shipping exe and Ttd3dGame.exe present) must fail without mutation.
        [System.IO.File]::WriteAllText($ambiguousWin64Exe, "existing-exe", $utf8NoBom)
        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $stage.ArchiveBaseRoot `
                -StageRoot $stage.StageRoot `
                -ArchiveRoot $stage.Archive `
                -FixedLauncherPath $fixedLauncher `
                -ExpectedFixedLauncherSha256 $fixedHash
        } -ExpectedPattern "ambiguous Shipping executable layout" -Message "must reject ambiguous Win64 layout"
        [System.IO.File]::Delete($ambiguousWin64Exe)

        # Ambiguous root layout (extra Ttd3dGame-Win64-Shipping.exe at root) must fail without mutation.
        [System.IO.File]::WriteAllText($ambiguousRootExe, "extra-root-exe", $utf8NoBom)
        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $stage.ArchiveBaseRoot `
                -StageRoot $stage.StageRoot `
                -ArchiveRoot $stage.Archive `
                -FixedLauncherPath $fixedLauncher `
                -ExpectedFixedLauncherSha256 $fixedHash
        } -ExpectedPattern "ambiguous Shipping root launcher layout" -Message "must reject ambiguous root launcher layout"
        [System.IO.File]::Delete($ambiguousRootExe)

        # Unapproved launcher hash must fail before any mutation.
        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $stage.ArchiveBaseRoot `
                -StageRoot $stage.StageRoot `
                -ArchiveRoot $stage.Archive `
                -FixedLauncherPath $fixedLauncher `
                -ExpectedFixedLauncherSha256 ("0" * 64)
        } -ExpectedPattern "Unapproved fixed launcher" -Message "must reject unapproved launcher during normalization"
        Assert-True (Test-Path -LiteralPath $shippingExe -PathType Leaf) "unapproved launcher must not rename Shipping exe"
        Assert-Equal $uatRootHash (Get-FileSha256Hex -Path $rootLauncher) "unapproved launcher must not overwrite root launcher"

        # Fixed launcher inside the staged archive must be rejected.
        Assert-Throws -Action {
            Normalize-ShippingWindowsPackageArchive `
                -ArchiveBaseRoot $stage.ArchiveBaseRoot `
                -StageRoot $stage.StageRoot `
                -ArchiveRoot $stage.Archive `
                -FixedLauncherPath $rootLauncher `
                -ExpectedFixedLauncherSha256 $uatRootHash
        } -ExpectedPattern "cannot reside inside the staged archive" -Message "must reject fixed launcher inside staged archive"
    } finally {
        Remove-ExplicitFixturePaths `
            -TempRoot $tempRoot `
            -Files @($createdFiles) `
            -Directories @($createdDirs)
    }
}

Invoke-Test "Static integrity: scripts parse cleanly and retain all required protections" {
    foreach ($scriptFile in @($helpersPath, $packageScriptPath, $publishScriptPath, $PSCommandPath)) {
        $tokens = $null
        $errors = $null
        [void][System.Management.Automation.Language.Parser]::ParseFile($scriptFile, [ref]$tokens, [ref]$errors)
        Assert-Equal 0 $errors.Count "parse errors in $scriptFile"
    }

    $helpersText = Get-Content -LiteralPath $helpersPath -Raw
    Assert-True ($helpersText -match 'F912E83910D485F627C590535FB174A445D94B529D64A55D180C2A6BC96FA96D') "helpers must pin approved fixed launcher SHA-256"

    $packageText = Get-Content -LiteralPath $packageScriptPath -Raw
    Assert-True ($packageText -match 'ValidateSet\("Development",\s*"Shipping"\)') "package_windows.ps1 must support opt-in Shipping configuration"
    Assert-True ($packageText -match '\[string\]\$Configuration\s*=\s*"Development"') "package_windows.ps1 must default to Development"
    Assert-True ($packageText -match '\[string\]\$FixedLauncherPath') "package_windows.ps1 must accept explicit -FixedLauncherPath"
    Assert-True ($packageText -match 'Assert-ApprovedFixedLauncher') "package_windows.ps1 must validate fixed launcher before build"
    Assert-True ($packageText.IndexOf('Assert-ApprovedFixedLauncher') -lt $packageText.IndexOf('& $nativeBuild')) "fixed launcher check must run before OpenTTD build"
    Assert-True ($packageText.IndexOf('Assert-ApprovedFixedLauncher') -lt $packageText.IndexOf('& $buildTarget')) "fixed launcher check must run before Unreal build"
    Assert-True ($packageText -match 'Ttd3dGame\s+Win64\s+\$Configuration') "package_windows.ps1 must build Ttd3dGame for selected Configuration"
    Assert-True ($packageText -match 'Ttd3dGameEditor\s+Win64\s+Development') "package_windows.ps1 must build Ttd3dGameEditor Development"
    Assert-True ($packageText -match 'Get-WindowsPackageUatArguments') "package_windows.ps1 must build UAT args via helper"
    Assert-True ($packageText -match 'Normalize-ShippingWindowsPackageArchive') "package_windows.ps1 must normalize Shipping archive in fresh private stage"
    Assert-True ($packageText -match 'New-WindowsPackageArchiveStage') "package_windows.ps1 must allocate unique stage"
    Assert-True ($packageText -match 'build\\windows-package') "package_windows.ps1 must stage under build\windows-package"
    Assert-True ($packageText -notmatch 'Remove-Item|Directory\]::Delete') "package_windows.ps1 must never delete existing archives"
    Assert-True ($packageText -match '-RecoverOnly') "package_windows.ps1 must retain recovery step"
    Assert-True ($packageText -match 'Get-NativeBridgeProtocolVersion') "package_windows.ps1 must read nativeProtocol from protocol headers"
    Assert-True ($packageText -match 'Get-PackageSourceCommit') "package_windows.ps1 must resolve sourceCommit"
    Assert-True ($packageText -match 'Write-WindowsPackageManifest') "package_windows.ps1 must generate TTD3D-package-manifest.json before publishing"
    Assert-True ($packageText -match 'Get-WindowsPackagePublishRequiredFiles') "package_windows.ps1 must pass all manifest artifacts and manifest to publisher"
    Assert-True ($packageText -match '-RequiredFiles\s+\$publishRequiredFiles') "package_windows.ps1 must publish with expanded requiredFiles"
    Assert-True ($packageText -notmatch '\bpython(\.exe)?\b') "package_windows.ps1 must not add a Python dependency"

    $publishText = Get-Content -LiteralPath $publishScriptPath -Raw
    Assert-True ($publishText -match 'Assert-WindowsRuntimeClosed\s+-RuntimeRoot\s+\$runtime\s+-RequiredFiles\s+\$requiredFiles') "publish_windows_package.ps1 must delegate to Assert-WindowsRuntimeClosed"
    Assert-True ($publishText -match '\.windows-package\.lock') "publish_windows_package.ps1 must retain lock protection"
    Assert-True ($publishText -match '\.windows-package\.previous') "publish_windows_package.ps1 must retain recovery protection"
    Assert-True ($publishText -match "'Saved'" -and $publishText -match "'openttd\.cfg'") "publish_windows_package.ps1 must retain save/config protection"
    Assert-True ($publishText -match "'TTD3D-package-manifest\.json'") "publish_windows_package.ps1 must exclude stale manifest from old runtime carry-forward"
    Assert-True ($publishText -notmatch '\bpython(\.exe)?\b') "publish_windows_package.ps1 must not add a Python dependency"
    $assertCalls = ([regex]::Matches($publishText, '(?m)^\s*Assert-RuntimeClosed\s*$')).Count
    Assert-Equal 2 $assertCalls "publish_windows_package.ps1 must keep both pre-stage and pre-swap Assert-RuntimeClosed checks"
}

Write-Host ""
Write-Host ("Summary: {0} passed, {1} failed" -f $script:Passed, $script:Failed)
if ($script:Failed -gt 0) {
    exit 1
}
exit 0

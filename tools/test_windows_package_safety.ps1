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

Invoke-Test "Static integrity: scripts parse cleanly and retain all required protections" {
    foreach ($scriptFile in @($helpersPath, $packageScriptPath, $publishScriptPath, $PSCommandPath)) {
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

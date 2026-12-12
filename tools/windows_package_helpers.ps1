function Get-CanonicalWindowsPath {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$Path
    )

    $trimmed = $Path.Trim().Trim('"')
    if ([string]::IsNullOrWhiteSpace($trimmed)) {
        throw "Path cannot be empty."
    }
    if ($trimmed.StartsWith("Microsoft.PowerShell.Core\FileSystem::", [System.StringComparison]::OrdinalIgnoreCase)) {
        $trimmed = $trimmed.Substring("Microsoft.PowerShell.Core\FileSystem::".Length)
    }
    if ($trimmed.StartsWith("\\?\UNC\", [System.StringComparison]::OrdinalIgnoreCase)) {
        $trimmed = "\\" + $trimmed.Substring("\\?\UNC\".Length)
    } elseif ($trimmed.StartsWith("\\?\", [System.StringComparison]::OrdinalIgnoreCase)) {
        $trimmed = $trimmed.Substring("\\?\".Length)
    }

    $fullPath = [System.IO.Path]::GetFullPath($trimmed)
    $pathRoot = [System.IO.Path]::GetPathRoot($fullPath)
    if ($fullPath.Length -gt $pathRoot.Length) {
        $fullPath = $fullPath.TrimEnd('\', '/')
    }
    return $fullPath
}

function Test-PathUnderDirectory {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$CandidatePath,
        [Parameter(Mandatory)][string]$DirectoryPath
    )

    $canonicalCandidate = Get-CanonicalWindowsPath -Path $CandidatePath
    $canonicalDirectory = Get-CanonicalWindowsPath -Path $DirectoryPath
    $directoryPrefix = if ($canonicalDirectory.EndsWith('\')) {
        $canonicalDirectory
    } else {
        $canonicalDirectory + '\'
    }
    return $canonicalCandidate.StartsWith($directoryPrefix, [System.StringComparison]::OrdinalIgnoreCase)
}

function New-WindowsPackageArchiveStage {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$ArchiveBaseRoot,
        [int]$MaxAttempts = 16
    )

    if ([string]::IsNullOrWhiteSpace($ArchiveBaseRoot)) {
        throw "ArchiveBaseRoot cannot be empty."
    }
    $canonicalBaseRoot = Get-CanonicalWindowsPath -Path $ArchiveBaseRoot
    if (Test-Path -LiteralPath $canonicalBaseRoot) {
        $baseItem = Get-Item -LiteralPath $canonicalBaseRoot -Force
        if (-not $baseItem.PSIsContainer -or ($baseItem.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
            throw "Expected a regular Windows package archive base directory at $canonicalBaseRoot."
        }
    } else {
        New-Item -ItemType Directory -Path $canonicalBaseRoot -Force | Out-Null
    }

    for ($attempt = 0; $attempt -lt $MaxAttempts; $attempt++) {
        $timestamp = [DateTime]::UtcNow.ToString("yyyyMMdd-HHmmss-fff")
        $nonce = [Guid]::NewGuid().ToString("N").Substring(0, 8)
        $stageName = "stage-{0}-{1}-{2}" -f $timestamp, $PID, $nonce
        $stageRoot = Join-Path $canonicalBaseRoot $stageName
        if (Test-Path -LiteralPath $stageRoot) {
            continue
        }
        try {
            $created = New-Item -ItemType Directory -Path $stageRoot -ErrorAction Stop
        } catch [System.IO.IOException] {
            if (Test-Path -LiteralPath $stageRoot) {
                continue
            }
            throw
        }
        $archive = Join-Path $created.FullName "Windows"
        $nativePackage = Join-Path $archive "OpenTTD"
        return [PSCustomObject]@{
            ArchiveBaseRoot = $canonicalBaseRoot
            StageRoot       = $created.FullName
            Archive         = $archive
            NativePackage   = $nativePackage
        }
    }

    throw "Could not allocate a unique Windows package archive staging directory under $canonicalBaseRoot after $MaxAttempts attempts."
}

function Get-RunningProcessSnapshot {
    [CmdletBinding()]
    param()

    try {
        return @(
            Get-CimInstance -ClassName Win32_Process -ErrorAction Stop |
                Select-Object Name, ProcessId, ExecutablePath
        )
    } catch {
        return @(
            Get-Process -ErrorAction SilentlyContinue | ForEach-Object {
                $processPath = $null
                try {
                    $processPath = $_.Path
                } catch {
                    $processPath = $null
                }
                [PSCustomObject]@{
                    Name           = $_.ProcessName
                    ProcessId      = $_.Id
                    ExecutablePath = $processPath
                }
            }
        )
    }
}

function Test-KnownRuntimeProcessName {
    [CmdletBinding()]
    param(
        [AllowNull()][string]$ProcessName,
        [string[]]$RequiredExeBaseNames = @()
    )

    if ([string]::IsNullOrWhiteSpace($ProcessName)) {
        return $false
    }
    $normalized = $ProcessName.Trim()
    if ($normalized.EndsWith(".exe", [System.StringComparison]::OrdinalIgnoreCase)) {
        $normalized = $normalized.Substring(0, $normalized.Length - 4)
    }
    if ($normalized.StartsWith("Ttd3dGame-", [System.StringComparison]::OrdinalIgnoreCase)) {
        return $true
    }
    foreach ($known in @("Ttd3dGame", "openttd") + @($RequiredExeBaseNames)) {
        if (-not [string]::IsNullOrWhiteSpace($known) -and
            [string]::Equals($normalized, $known, [System.StringComparison]::OrdinalIgnoreCase)) {
            return $true
        }
    }
    return $false
}

function Find-RunningRuntimeProcesses {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$RuntimeRoot,
        [string[]]$RequiredFiles = @(),
        [AllowEmptyCollection()][object[]]$Processes = @()
    )

    $canonicalRuntime = Get-CanonicalWindowsPath -Path $RuntimeRoot
    $requiredExecutables = @(
        $RequiredFiles |
            Where-Object {
                -not [string]::IsNullOrWhiteSpace($_) -and
                $_.EndsWith(".exe", [System.StringComparison]::OrdinalIgnoreCase)
            } |
            ForEach-Object { Get-CanonicalWindowsPath -Path (Join-Path $canonicalRuntime $_) }
    )
    $requiredExeBaseNames = @(
        $RequiredFiles |
            Where-Object {
                -not [string]::IsNullOrWhiteSpace($_) -and
                $_.EndsWith(".exe", [System.StringComparison]::OrdinalIgnoreCase)
            } |
            ForEach-Object { [System.IO.Path]::GetFileNameWithoutExtension($_) } |
            Select-Object -Unique
    )

    $blockingProcesses = [System.Collections.Generic.List[object]]::new()
    $unverifiableProcesses = [System.Collections.Generic.List[object]]::new()

    foreach ($proc in $Processes) {
        if ($null -eq $proc) { continue }

        $procName = $null
        if ($proc.PSObject.Properties['Name'] -and -not [string]::IsNullOrWhiteSpace([string]$proc.Name)) {
            $procName = [string]$proc.Name
        } elseif ($proc.PSObject.Properties['ProcessName'] -and -not [string]::IsNullOrWhiteSpace([string]$proc.ProcessName)) {
            $procName = [string]$proc.ProcessName
        }

        $procId = $null
        if ($proc.PSObject.Properties['ProcessId'] -and $null -ne $proc.ProcessId) {
            $procId = $proc.ProcessId
        } elseif ($proc.PSObject.Properties['Id'] -and $null -ne $proc.Id) {
            $procId = $proc.Id
        }

        $rawPath = $null
        if ($proc.PSObject.Properties['ExecutablePath'] -and -not [string]::IsNullOrWhiteSpace([string]$proc.ExecutablePath)) {
            $rawPath = [string]$proc.ExecutablePath
        } elseif ($proc.PSObject.Properties['Path'] -and -not [string]::IsNullOrWhiteSpace([string]$proc.Path)) {
            $rawPath = [string]$proc.Path
        }

        if (-not [string]::IsNullOrWhiteSpace($rawPath)) {
            $canonicalProcPath = $null
            try {
                $canonicalProcPath = Get-CanonicalWindowsPath -Path $rawPath
            } catch {
                $canonicalProcPath = $null
            }

            if ($null -ne $canonicalProcPath) {
                $isRequiredExe = $false
                foreach ($requiredExe in $requiredExecutables) {
                    if ([string]::Equals($canonicalProcPath, $requiredExe, [System.StringComparison]::OrdinalIgnoreCase)) {
                        $isRequiredExe = $true
                        break
                    }
                }
                $isUnderRuntime = Test-PathUnderDirectory -CandidatePath $canonicalProcPath -DirectoryPath $canonicalRuntime

                if ($isRequiredExe -or $isUnderRuntime) {
                    $reason = if ($isRequiredExe) { "RequiredExecutable" } else { "RuntimeDirectory" }
                    $blockingProcesses.Add([PSCustomObject]@{
                        Name           = $procName
                        ProcessId      = $procId
                        ExecutablePath = $canonicalProcPath
                        MatchReason    = $reason
                    })
                }
                continue
            }
        }

        if (Test-KnownRuntimeProcessName -ProcessName $procName -RequiredExeBaseNames $requiredExeBaseNames) {
            $unverifiableProcesses.Add([PSCustomObject]@{
                Name           = $procName
                ProcessId      = $procId
                ExecutablePath = $null
                MatchReason    = "UnreadableExecutablePath"
            })
        }
    }

    return [PSCustomObject]@{
        CanonicalRuntime      = $canonicalRuntime
        RequiredExecutables   = $requiredExecutables
        BlockingProcesses     = @($blockingProcesses)
        UnverifiableProcesses = @($unverifiableProcesses)
    }
}

function Assert-WindowsRuntimeClosed {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$RuntimeRoot,
        [string[]]$RequiredFiles = @(),
        [AllowEmptyCollection()][object[]]$Processes
    )

    if (-not $PSBoundParameters.ContainsKey('Processes')) {
        $Processes = Get-RunningProcessSnapshot
    }

    $inspection = Find-RunningRuntimeProcesses `
        -RuntimeRoot $RuntimeRoot `
        -RequiredFiles $RequiredFiles `
        -Processes $Processes

    if ($inspection.BlockingProcesses.Count -gt 0) {
        $details = ($inspection.BlockingProcesses | ForEach-Object {
            "{0} (PID {1}: {2})" -f $_.Name, $_.ProcessId, $_.ExecutablePath
        }) -join "; "
        throw "Close the running TTD3D package and its OpenTTD helper at $($inspection.CanonicalRuntime) before publishing an update. Active runtime process(es): $details"
    }

    if ($inspection.UnverifiableProcesses.Count -gt 0) {
        $details = ($inspection.UnverifiableProcesses | ForEach-Object {
            "{0} (PID {1})" -f $_.Name, $_.ProcessId
        }) -join "; "
        throw "Could not verify the executable path for running process(es) ($details) while checking $($inspection.CanonicalRuntime). Close them or run packaging with matching elevation before publishing an update."
    }
}

function Get-FileSha256Hex {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$Path
    )

    $canonicalPath = Get-CanonicalWindowsPath -Path $Path
    if (-not (Test-Path -LiteralPath $canonicalPath -PathType Leaf)) {
        throw "Cannot compute SHA-256 for missing file: $canonicalPath"
    }
    $sha256 = [System.Security.Cryptography.SHA256]::Create()
    try {
        $stream = [System.IO.File]::OpenRead($canonicalPath)
        try {
            $hashBytes = $sha256.ComputeHash($stream)
            return ([System.BitConverter]::ToString($hashBytes)).Replace("-", "")
        } finally {
            $stream.Dispose()
        }
    } finally {
        $sha256.Dispose()
    }
}

function Get-NativeBridgeProtocolVersion {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$PrimaryHeaderPath,
        [Parameter(Mandatory)][string]$VendorHeaderPath
    )

    $pattern = '(?m)^\s*(?:inline\s+)?constexpr\s+uint32_t\s+VERSION\s*=\s*(\d+)(?:[uU])?\s*;'
    $versions = @()

    foreach ($headerPath in @($PrimaryHeaderPath, $VendorHeaderPath)) {
        $canonicalHeader = Get-CanonicalWindowsPath -Path $headerPath
        if (-not (Test-Path -LiteralPath $canonicalHeader -PathType Leaf)) {
            throw "Required bridge protocol header not found: $canonicalHeader"
        }
        $content = [System.IO.File]::ReadAllText($canonicalHeader, [System.Text.Encoding]::UTF8)
        $versionMatches = [regex]::Matches($content, $pattern)
        if ($versionMatches.Count -ne 1) {
            throw "Expected exactly one Ttd3dBridge::VERSION definition in $canonicalHeader, found $($versionMatches.Count)."
        }
        $parsed = 0
        if (-not [int]::TryParse(
            $versionMatches[0].Groups[1].Value,
            [System.Globalization.NumberStyles]::None,
            [System.Globalization.CultureInfo]::InvariantCulture,
            [ref]$parsed) -or $parsed -le 0) {
            throw "Invalid Ttd3dBridge::VERSION value '$($versionMatches[0].Groups[1].Value)' in $canonicalHeader."
        }
        $versions += $parsed
    }

    if ($versions[0] -ne $versions[1]) {
        throw "Bridge protocol version mismatch between $PrimaryHeaderPath ($($versions[0])) and $VendorHeaderPath ($($versions[1]))."
    }

    return [int]$versions[0]
}

function Get-PackageSourceCommit {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$WorkspaceRoot
    )

    $canonicalRoot = Get-CanonicalWindowsPath -Path $WorkspaceRoot
    $commit = (& git.exe -C $canonicalRoot rev-parse HEAD 2>$null)
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace([string]$commit)) {
        throw "Could not resolve Git sourceCommit for $canonicalRoot."
    }
    $trimmed = ([string]$commit).Trim()
    if ($trimmed -notmatch '^[0-9a-fA-F]{40}$') {
        throw "Unexpected Git sourceCommit format for ${canonicalRoot}: '$trimmed'."
    }
    return $trimmed.ToLowerInvariant()
}

function Get-CookedContainerFiles {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$PaksDirectory
    )

    $allowedExtensions = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    foreach ($ext in @('.ucas', '.utoc', '.pak', '.sig')) {
        [void]$allowedExtensions.Add($ext)
    }

    $results = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
    if (-not (Test-Path -LiteralPath $PaksDirectory)) {
        return @()
    }

    $rootInfo = Get-Item -LiteralPath $PaksDirectory -Force
    if (-not $rootInfo.PSIsContainer -or ($rootInfo.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Expected a regular directory for cooked Paks at $PaksDirectory."
    }

    $pendingDirs = [System.Collections.Generic.Stack[System.IO.DirectoryInfo]]::new()
    $pendingDirs.Push([System.IO.DirectoryInfo]$rootInfo)

    while ($pendingDirs.Count -gt 0) {
        $currentDir = $pendingDirs.Pop()
        foreach ($entry in $currentDir.GetFileSystemInfos()) {
            if ($entry -is [System.IO.DirectoryInfo]) {
                if ($entry.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
                    throw "Unexpected reparse point directory under cooked Paks: $($entry.FullName)"
                }
                $pendingDirs.Push($entry)
            } elseif ($entry -is [System.IO.FileInfo]) {
                if ($allowedExtensions.Contains($entry.Extension)) {
                    if ($entry.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
                        throw "Unexpected reparse point container under cooked Paks: $($entry.FullName)"
                    }
                    $results.Add($entry)
                }
            }
        }
    }

    return @($results)
}

function Write-WindowsPackageManifest {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$ArchiveRoot,
        [Parameter(Mandatory)][string]$SourceCommit,
        [Parameter(Mandatory)][int]$NativeProtocol,
        [Parameter(Mandatory)][string]$Configuration,
        [Parameter(Mandatory)][string[]]$RequiredFiles,
        [string]$ManifestFileName = "TTD3D-package-manifest.json"
    )

    if ([string]::IsNullOrWhiteSpace($SourceCommit)) {
        throw "SourceCommit cannot be empty."
    }
    if ($NativeProtocol -le 0) {
        throw "NativeProtocol must be a positive integer."
    }
    if ([string]::IsNullOrWhiteSpace($Configuration)) {
        throw "Configuration cannot be empty."
    }
    if ([string]::IsNullOrWhiteSpace($ManifestFileName) -or
        $ManifestFileName.Contains('\') -or
        $ManifestFileName.Contains('/') -or
        $ManifestFileName -eq '.' -or
        $ManifestFileName -eq '..') {
        throw "Invalid manifest file name: $ManifestFileName"
    }

    $canonicalArchive = Get-CanonicalWindowsPath -Path $ArchiveRoot
    if (-not (Test-Path -LiteralPath $canonicalArchive -PathType Container)) {
        throw "Expected a regular Windows package archive directory at $canonicalArchive."
    }
    $archiveItem = Get-Item -LiteralPath $canonicalArchive -Force
    if ($archiveItem.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
        throw "Windows package archive directory is a reparse point: $canonicalArchive"
    }

    $archivePrefix = if ($canonicalArchive.EndsWith('\')) { $canonicalArchive } else { $canonicalArchive + '\' }
    $artifactMap = [System.Collections.Generic.Dictionary[string, string]]::new([System.StringComparer]::OrdinalIgnoreCase)

    $registerArtifact = {
        param([string]$CandidateFullPath)

        $canonicalFile = Get-CanonicalWindowsPath -Path $CandidateFullPath
        if (-not (Test-PathUnderDirectory -CandidatePath $canonicalFile -DirectoryPath $canonicalArchive)) {
            throw "Package artifact escapes archive root ${canonicalArchive}: $CandidateFullPath"
        }
        if (-not (Test-Path -LiteralPath $canonicalFile -PathType Leaf)) {
            throw "Required package artifact is missing: $canonicalFile"
        }
        $fileItem = Get-Item -LiteralPath $canonicalFile -Force
        if ($fileItem.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
            throw "Package artifact cannot be a reparse point: $canonicalFile"
        }

        $relativePath = $canonicalFile.Substring($archivePrefix.Length).Replace('\', '/')
        if ([string]::Equals($relativePath, $ManifestFileName, [System.StringComparison]::OrdinalIgnoreCase)) {
            return
        }
        if (-not $artifactMap.ContainsKey($relativePath)) {
            $artifactMap.Add($relativePath, $canonicalFile)
        }
    }

    # Register cooked containers first so disk casing from directory enumeration wins on aliases.
    $paksDir = Join-Path $canonicalArchive "Ttd3dGame\Content\Paks"
    foreach ($container in @(Get-CookedContainerFiles -PaksDirectory $paksDir)) {
        & $registerArtifact $container.FullName
    }

    foreach ($requiredFile in $RequiredFiles) {
        if ([string]::IsNullOrWhiteSpace($requiredFile)) {
            throw "RequiredFiles cannot contain empty entries."
        }
        if ([System.IO.Path]::IsPathRooted($requiredFile)) {
            throw "RequiredFiles entries must be relative to the archive root: $requiredFile"
        }
        $candidatePath = Join-Path $canonicalArchive $requiredFile
        & $registerArtifact $candidatePath
    }

    $sortedRelativePaths = [System.Collections.Generic.List[string]]::new($artifactMap.Keys)
    $sortedRelativePaths.Sort([System.StringComparer]::OrdinalIgnoreCase)

    $artifactRecords = [System.Collections.Generic.List[object]]::new()
    foreach ($relativePath in $sortedRelativePaths) {
        $fullPath = $artifactMap[$relativePath]
        $artifactRecords.Add([ordered]@{
            path   = $relativePath
            sha256 = (Get-FileSha256Hex -Path $fullPath)
        })
    }

    $manifest = [ordered]@{
        sourceCommit   = $SourceCommit.Trim()
        nativeProtocol = [int]$NativeProtocol
        configuration  = $Configuration.Trim()
        artifacts      = @($artifactRecords)
    }

    $manifestPath = Join-Path $canonicalArchive $ManifestFileName
    $jsonText = ($manifest | ConvertTo-Json -Depth 4).Replace("`r`n", "`n") + "`n"
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    [System.IO.File]::WriteAllText($manifestPath, $jsonText, $utf8NoBom)

    return [PSCustomObject]@{
        ManifestPath = $manifestPath
        RelativePath = $ManifestFileName
        Manifest     = $manifest
    }
}

function Assert-WindowsPackageManifestHashes {
    param(
        [Parameter(Mandatory)][string]$ManifestPath,
        [Parameter(Mandatory)][hashtable]$VerifiedHashes
    )

    # Use the staged manifest and the hashes already checked against staged
    # files. Re-hashing only the archive would miss drift since generation.
    $manifest = [IO.File]::ReadAllText($ManifestPath) | ConvertFrom-Json
    $seen = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $manifest.artifacts) {
        $file = ([string]$entry.path).Replace('/', '\')
        if (!$seen.Add($file) -or $file -eq 'TTD3D-package-manifest.json' -or
            !$VerifiedHashes.ContainsKey($file) -or $VerifiedHashes[$file] -ne [string]$entry.sha256) {
            throw "Package manifest mismatch for $file."
        }
    }
    if ($seen.Count -eq 0 -or $seen.Count + 1 -ne $VerifiedHashes.Count) {
        throw "Package manifest does not cover the required files."
    }
}

function Get-WindowsPackagePublishRequiredFiles {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]$Manifest,
        [string]$ManifestRelativePath = "TTD3D-package-manifest.json"
    )

    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $result = [System.Collections.Generic.List[string]]::new()

    foreach ($artifact in @($Manifest.artifacts)) {
        $winRelPath = ([string]$artifact.path).Replace('/', '\')
        if ([string]::IsNullOrWhiteSpace($winRelPath)) {
            throw "Manifest artifact entry has an empty path."
        }
        if ($seen.Add($winRelPath)) {
            $result.Add($winRelPath)
        }
    }

    $manifestWinRelPath = $ManifestRelativePath.Replace('/', '\')
    if ($seen.Add($manifestWinRelPath)) {
        $result.Add($manifestWinRelPath)
    }

    return @($result)
}

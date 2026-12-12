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
        [string]$Prefix = "stage",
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
        $stageName = "{0}-{1}-{2}-{3}" -f $Prefix, $timestamp, $PID, $nonce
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

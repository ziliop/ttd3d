[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [Parameter(Mandatory)][string]$PublishRoot,
    [Parameter(Mandatory)][string[]]$RequiredFiles,
    [switch]$RecoverOnly
)

$ErrorActionPreference = "Stop"

function Remove-PublicationTree([System.IO.DirectoryInfo]$Directory) {
    foreach ($entry in $Directory.GetFileSystemInfos()) {
        if ($entry -is [System.IO.DirectoryInfo]) {
            if ($entry.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
                [System.IO.Directory]::Delete($entry.FullName)
            } else {
                Remove-PublicationTree $entry
            }
        } else {
            Remove-Item -LiteralPath $entry.FullName -Force
        }
    }
    [System.IO.Directory]::Delete($Directory.FullName)
}

function Remove-PublicationDirectory([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return }
    $directory = Get-Item -LiteralPath $Path -Force
    if (-not $directory.PSIsContainer -or $directory.Parent.FullName -ne $publishRoot) {
        throw "Invalid Windows package publication directory: $Path"
    }
    if ($directory.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
        throw "Windows package publication directory is a reparse point: $Path"
    }
    # Remove user junctions themselves and keep their save-data targets.
    Remove-PublicationTree $directory
}

function Copy-PublicationFiles([string]$Source, [string]$Destination, [string[]]$Options) {
    & robocopy.exe $Source $Destination /E /R:2 /W:1 /NFL /NDL /NP @Options
    if ($LASTEXITCODE -ge 8) { throw "Windows package copy from $Source failed with Robocopy exit code $LASTEXITCODE." }
}

function Assert-RuntimeClosed {
    $runtimeExecutables = $requiredFiles | Where-Object { $_.EndsWith(".exe") } |
        ForEach-Object { Join-Path $runtime $_ }
    $runningRuntime = Get-Process -Name Ttd3dGame, openttd -ErrorAction SilentlyContinue |
        Where-Object { $runtimeExecutables -contains $_.Path }
    if ($runningRuntime) {
        throw "Close the running TTD3D package and its OpenTTD helper at $runtime before publishing an update."
    }
}

function Assert-NoDirectoryRedirect([System.IO.DirectoryInfo]$Directory) {
    for ($ancestor = $Directory; $null -ne $ancestor; $ancestor = $ancestor.Parent) {
        if ($ancestor.Exists -and ($ancestor.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
            throw "Use the physical Windows package directory rather than the directory link at $($ancestor.FullName)."
        }
    }
}

$publishRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($publishRoot)
Assert-NoDirectoryRedirect ([System.IO.DirectoryInfo]::new($publishRoot))
if (-not $RecoverOnly) {
    $archiveDirectory = Get-Item -LiteralPath $archive -Force
    if (-not $archiveDirectory.PSIsContainer -or ($archiveDirectory.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Expected a regular Windows package archive directory at $archive."
    }
    Assert-NoDirectoryRedirect $archiveDirectory
    $archive = $archiveDirectory.FullName
    $separator = [System.IO.Path]::DirectorySeparatorChar
    $rootPrefix = $publishRoot.TrimEnd($separator) + $separator
    $archivePrefix = $archive.TrimEnd($separator) + $separator
    if ($archivePrefix.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase) -or
        $rootPrefix.StartsWith($archivePrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "The Windows package archive and publication directories must be separate: $archive and $publishRoot."
    }
}

New-Item -ItemType Directory -Path $publishRoot -Force | Out-Null
$publishRoot = (Resolve-Path -LiteralPath $publishRoot).ProviderPath
$runtime = Join-Path $publishRoot "Windows"
$next = Join-Path $publishRoot ".windows-package.next"
$previous = Join-Path $publishRoot ".windows-package.previous"
$publishLockPath = Join-Path $publishRoot ".windows-package.lock"
try {
    $publishLock = [System.IO.File]::Open($publishLockPath, 'OpenOrCreate', 'ReadWrite', 'None')
} catch [System.IO.IOException] {
    throw "Could not lock the package publication at $runtime. $($_.Exception.Message)"
}

try {
    foreach ($path in @($runtime, $previous)) {
        if (Test-Path -LiteralPath $path) {
            $directory = Get-Item -LiteralPath $path -Force
            if (-not $directory.PSIsContainer -or ($directory.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
                throw "Expected a regular Windows package directory at $path."
            }
        }
    }
    if ((Test-Path -LiteralPath $previous) -and -not (Test-Path -LiteralPath $runtime)) {
        Rename-Item -LiteralPath $previous -NewName "Windows"
        Write-Host "Restored the previous Windows package at $runtime."
    }
    if ($RecoverOnly) { return }

    Assert-RuntimeClosed
    $hashes = @{}
    foreach ($file in $requiredFiles) {
        $source = Join-Path $archive $file
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
            throw "The staged Windows package is missing $source."
        }
        $hashes[$file] = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
    }

    Remove-PublicationDirectory $next
    Copy-PublicationFiles $archive $next @('/XJ', '/XD', 'Saved', '/XF', 'openttd.cfg', 'private.cfg', 'secrets.cfg', 'windows.cfg')
    if (Test-Path -LiteralPath $runtime) {
        # Carry forward local saves and config, including junctions. Only the
        # new archive supplies cooked containers and executable runtime files.
        Copy-PublicationFiles $runtime $next @(
            '/XC', '/XN', '/XO', '/SL', '/SJ', '/XF',
            '*.ucas', '*.utoc', '*.pak', '*.sig', '*.exe', '*.dll', '*.pdb', '*.target', '*.modules',
            'Manifest_*_Win64.txt'
        )
    }
    foreach ($file in $requiredFiles) {
        $pendingHash = (Get-FileHash -LiteralPath (Join-Path $next $file) -Algorithm SHA256).Hash
        if ($hashes[$file] -ne $pendingHash) { throw "Windows package validation failed for $file at $next." }
    }

    Remove-PublicationDirectory $previous
    Assert-RuntimeClosed
    if (Test-Path -LiteralPath $runtime) {
        Rename-Item -LiteralPath $runtime -NewName (Split-Path -Leaf $previous)
    }
    try {
        Rename-Item -LiteralPath $next -NewName "Windows"
    } catch {
        $publicationError = $_
        if ((Test-Path -LiteralPath $previous) -and -not (Test-Path -LiteralPath $runtime)) {
            try {
                Rename-Item -LiteralPath $previous -NewName "Windows"
            } catch {
                throw "Could not publish $runtime or restore $previous. Rerun packaging to retry recovery. Publication: $($publicationError.Exception.Message) Recovery: $($_.Exception.Message)"
            }
        }
        throw $publicationError
    }

    try {
        Remove-PublicationDirectory $previous
    } catch {
        Write-Warning "Published $runtime. Cleanup of the previous package at $previous failed. $($_.Exception.Message)"
    }
} finally {
    $publishLock.Dispose()
}

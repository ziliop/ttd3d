param(
    [string]$VcpkgRoot = $env:VCPKG_ROOT
)

$ErrorActionPreference = "Stop"

$workspaceRoot = Split-Path -Parent $PSScriptRoot
$openttdSource = Join-Path $workspaceRoot "third_party\openttd"
$openttdPatch = Join-Path $PSScriptRoot "patches\openttd-16.0-RC2-ttd3d.patch"
$openttdRevisionFile = Join-Path $openttdSource "TTD3D_BASE_REVISION"

if (-not (Test-Path -LiteralPath $openttdSource)) { throw "Vendored OpenTTD source copy not found: $openttdSource" }
if (-not (Test-Path -LiteralPath $openttdRevisionFile)) { throw "OpenTTD base revision marker not found: $openttdRevisionFile" }

$expectedOpenTTDCommit = "f6c54ba09e4c1d17eaad5fbbc0242beb0773915e"
$actualOpenTTDCommit = (Get-Content -LiteralPath $openttdRevisionFile -Raw).Trim()
if ($actualOpenTTDCommit -ne $expectedOpenTTDCommit) {
    throw "Expected vendored OpenTTD 16.0-RC2 base $expectedOpenTTDCommit, found $actualOpenTTDCommit"
}

$gitCommand = Get-Command git.exe -ErrorAction SilentlyContinue
if ($null -eq $gitCommand) { throw "Git is required to check and apply the OpenTTD integration patch." }
if (-not (Test-Path -LiteralPath $openttdPatch)) { throw "Pinned OpenTTD integration patch not found: $openttdPatch" }

# Apply the same pinned bridge patch to a clean source copy, while leaving
# an already-patched developer checkout untouched.
& $gitCommand.Source -C $openttdSource apply --reverse --check $openttdPatch 2>$null
if ($LASTEXITCODE -ne 0) {
    & $gitCommand.Source -C $openttdSource apply --check $openttdPatch
    if ($LASTEXITCODE -ne 0) { throw "OpenTTD checkout is neither clean nor fully patched by $openttdPatch" }
    & $gitCommand.Source -C $openttdSource apply $openttdPatch
    if ($LASTEXITCODE -ne 0) { throw "Failed to apply the pinned TTD3D bridge patch" }
}

# Keep the helper executable at one stable path across bridge protocol
# revisions. Windows Firewall program rules are path-based; versioned
# executable directories caused a fresh firewall prompt on each build.
$buildDirectory = Join-Path $workspaceRoot "build\openttd-runtime"

if ([string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    $localVcpkg = "C:\Temp\ttd3d-vcpkg"
    if (Test-Path -LiteralPath (Join-Path $localVcpkg "vcpkg.exe")) {
        $VcpkgRoot = $localVcpkg
    }
}
if ([string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    throw "Pass -VcpkgRoot or set VCPKG_ROOT to an installed vcpkg checkout."
}

$vcpkgRootPath = (Resolve-Path -LiteralPath $VcpkgRoot).Path
$vcpkgExe = Join-Path $vcpkgRootPath "vcpkg.exe"
$toolchainFile = Join-Path $vcpkgRootPath "scripts\buildsystems\vcpkg.cmake"
foreach ($required in @($vcpkgExe, $toolchainFile, (Join-Path $openttdSource "vcpkg.json"))) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required build input not found: $required" }
}

# Install the Windows OpenTTD feature set in classic mode. Running from the
# vcpkg root avoids the upstream manifest baseline when this checkout is shallow.
Push-Location $vcpkgRootPath
try {
    $packages = @(
        "breakpad:x64-windows-static",
        "liblzma:x64-windows-static",
        "libpng:x64-windows-static",
        "lzo:x64-windows-static",
        "opusfile:x64-windows-static",
        "soxr:x64-windows-static",
        "zlib:x64-windows-static"
    )
    & $vcpkgExe install @packages
    if ($LASTEXITCODE -ne 0) { throw "vcpkg dependency installation failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
}

$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if ($null -ne $cmakeCommand) {
    $cmakeExe = $cmakeCommand.Source
} else {
    $cmakeExe = "C:\Program Files\CMake\bin\cmake.exe"
}
if (-not (Test-Path -LiteralPath $cmakeExe)) { throw "CMake was not found: $cmakeExe" }

$configureArgs = @(
    "-S", $openttdSource,
    "-B", $buildDirectory,
    "-G", "Visual Studio 18 2026",
    "-A", "x64",
    "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile",
    "-DVCPKG_TARGET_TRIPLET=x64-windows-static",
    "-DVCPKG_MANIFEST_MODE=OFF"
)
& $cmakeExe @configureArgs
if ($LASTEXITCODE -ne 0) { throw "OpenTTD CMake configuration failed with exit code $LASTEXITCODE" }

& $cmakeExe --build $buildDirectory --config Release --target openttd -- /m
if ($LASTEXITCODE -ne 0) { throw "OpenTTD build failed with exit code $LASTEXITCODE" }

$releaseDirectory = Join-Path $buildDirectory "Release"
foreach ($contentFolder in @("lang", "ai", "game", "baseset")) {
    $source = Join-Path $buildDirectory $contentFolder
    if (Test-Path -LiteralPath $source) {
        $destination = Join-Path $releaseDirectory $contentFolder
        New-Item -ItemType Directory -Path $destination -Force | Out-Null
        Get-ChildItem -LiteralPath $source -Force | Copy-Item -Destination $destination -Recurse -Force
    }
}

Write-Host "Built OpenTTD at stable path $(Join-Path $releaseDirectory 'openttd.exe')"

param(
    [string]$BuildDir = "build",
    [string]$Config = "Release"
)

$ErrorActionPreference = 'Continue'

$CmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $CmakeCmd) {
    $FallbackCmake = "C:\Program Files\CMake\bin\cmake.exe"
    if (Test-Path $FallbackCmake) {
        $env:PATH = "C:\Program Files\CMake\bin;" + $env:PATH
        $CmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
    }
}

if (-not $CmakeCmd) {
    Write-Error "cmake not found on PATH or at C:\Program Files\CMake\bin\cmake.exe"
    exit 1
}

$VcvarsBat = "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $VcvarsBat)) {
    Write-Error "vcvars64.bat not found at $VcvarsBat"
    exit 1
}

$cmdLine = "call `"$VcvarsBat`" >nul 2>&1 && cmake -S . -B `"$BuildDir`" -G `"NMake Makefiles`" -DCMAKE_BUILD_TYPE=$Config -DTTD3D_BUILD_TESTS=ON && cmake --build `"$BuildDir`" --parallel"
cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

ctest --test-dir "$BuildDir" --output-on-failure
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

exit 0

param(
    [string]$Config = "Release",
    [switch]$Clean,
    [switch]$Test
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root "build"

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

# Locate Visual Studio Build Tools / IDE vcvars64.bat
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Install Visual Studio 2022 Build Tools with Desktop C++ workload."
}
$vsPath = & $vswhere -all -products * -latest -property installationPath
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found under $vsPath"
}

# Ensure CMake and Ninja are on PATH even in shells started before winget installation
$extraPaths = @()
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $cmakeHit = Get-ChildItem -Path "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter cmake.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmakeHit) { $extraPaths += $cmakeHit.DirectoryName }
}
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    $ninjaHit = Get-ChildItem -Path "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter ninja.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($ninjaHit) { $extraPaths += $ninjaHit.DirectoryName }
}

$pathPrefix = if ($extraPaths.Count -gt 0) { ($extraPaths -join ";") + ";" } else { "" }

# chcp 65001 keeps MSVC /showIncludes output in UTF-8 so Ninja tracks header dependencies cleanly on non-English Windows
$steps = @(
    "chcp 65001 >nul",
    "set `"PATH=$pathPrefix%PATH%`"",
    "call `"$vcvars`"",
    "cmake -S `"$root`" -B `"$buildDir`" -G Ninja -DCMAKE_BUILD_TYPE=$Config",
    "cmake --build `"$buildDir`""
)
if ($Test) {
    $steps += "ctest --test-dir `"$buildDir`" --output-on-failure"
}

cmd.exe /c ($steps -join " && ")
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

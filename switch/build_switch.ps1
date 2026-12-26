<#
.SYNOPSIS
    Cross-compile rct1sw.nro for Nintendo Switch from Windows.
.DESCRIPTION
    Auto-detects native devkitPro, WSL2 /opt/devkitpro, or Docker (devkitpro/devkita64).
#>
param(
    [string]$BuildDir = "build-switch",
    [string]$BuildType = "Release"
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

if (-not (Test-Path (Join-Path $RepoRoot "gen\recomp_dispatch.c"))) {
    Write-Error "gen/recomp_dispatch.c not found. Run 'python tools/regen.py' first."
}

# 1. Native devkitPro on Windows
if ($env:DEVKITPRO -and (Test-Path (Join-Path $env:DEVKITPRO "devkitA64\bin\aarch64-none-elf-gcc.exe"))) {
    Write-Host "[SWITCH] Using native DEVKITPRO at $env:DEVKITPRO"
    cmake -S $RepoRoot -B (Join-Path $RepoRoot $BuildDir) `
        -DCMAKE_TOOLCHAIN_FILE="$RepoRoot\switch\toolchain-switch.cmake" `
        -DCMAKE_BUILD_TYPE=$BuildType -G Ninja
    cmake --build (Join-Path $RepoRoot $BuildDir) --parallel
    exit $LASTEXITCODE
}

# 2. WSL2 /opt/devkitpro
$wslCheck = wsl -- bash -lc "test -d /opt/devkitpro/devkitA64 && echo OK" 2>$null
if ($wslCheck -match "OK") {
    $wslPath = (wsl -- wslpath -a "$RepoRoot").Trim()
    Write-Host "[SWITCH] Using WSL2 /opt/devkitpro ($wslPath)"
    wsl -- bash -lc "cd '$wslPath' && BUILD_TYPE='$BuildType' bash switch/build_switch.sh '$wslPath/$BuildDir'"
    exit $LASTEXITCODE
}

# 3. Docker devkitpro/devkita64
if (Get-Command docker -ErrorAction SilentlyContinue) {
    Write-Host "[SWITCH] Using Docker image devkitpro/devkita64"
    docker run --rm -v "${RepoRoot}:/src" -w /src -e "BUILD_TYPE=$BuildType" `
        devkitpro/devkita64 bash switch/build_switch.sh "/src/$BuildDir"
    exit $LASTEXITCODE
}

Write-Error "No Switch toolchain found. Install devkitPro (devkitA64 + libnx + switch-sdl2) natively, in WSL2, or start Docker Desktop for devkitpro/devkita64."

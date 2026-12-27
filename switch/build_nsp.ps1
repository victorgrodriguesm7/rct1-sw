<#
.SYNOPSIS
    Package build-switch/rct1sw.elf into a standalone Nintendo Switch NSP
    (build-switch/rct1sw.nsp) with the original Xbox $$XTIMAGE icon.
.DESCRIPTION
    1. Extracts the 256x256 Xbox OG icon ($$XTIMAGE) to build-switch/icon.jpg.
    2. Invokes switch/build_nsp.sh in WSL2 (auto-detecting the distro that has
       /opt/devkitpro) to build build-switch/rct1sw.nsp and refresh rct1sw.nro.
#>
param(
    [string]$BuildDir = "build-switch",
    [string]$WslDistro = "",
    [string]$ProdKeys = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

# 1. Extract Xbox OG icon locally (never committed)
$IconPath = Join-Path (Join-Path $RepoRoot $BuildDir) "icon.jpg"
if (-not (Test-Path $IconPath)) {
    python (Join-Path $RepoRoot "tools\extract_xbox_icon.py") --out $IconPath
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

# 2. Find WSL distro with /opt/devkitpro
if (-not $WslDistro) {
    $distros = @(wsl -l -q 2>$null | ForEach-Object { ($_ -replace "`0", "").Trim() } | Where-Object { $_ -and $_ -notmatch "^docker-desktop" })
    foreach ($d in $distros) {
        $chk = wsl -d $d -- bash -lc "test -d /opt/devkitpro/tools/bin && echo OK" 2>$null
        if ($chk -match "OK") {
            $WslDistro = $d
            break
        }
    }
}

if (-not $WslDistro) {
    Write-Error "No WSL2 distro with /opt/devkitpro found. Pass -WslDistro <name> or run switch/build_nsp.sh inside devkitpro/devkita64."
}

$wslRepo = (wsl -d $WslDistro -- wslpath -a "$RepoRoot").Trim()
$envPrefix = ""
if ($ProdKeys) {
    $wslKeys = (wsl -d $WslDistro -- wslpath -a "$ProdKeys").Trim()
    $envPrefix = "PROD_KEYS='$wslKeys' "
}

Write-Host "[NSP] Packaging in WSL2 ($WslDistro): $wslRepo/$BuildDir/rct1sw.nsp"
wsl -d $WslDistro -- bash -lc "cd '$wslRepo' && ${envPrefix}bash switch/build_nsp.sh '$wslRepo/$BuildDir'"
exit $LASTEXITCODE

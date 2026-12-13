param(
    [string]$GameDir = "D:\Games\Red Dead Redemption",
    [string]$Dll,
    [switch]$Force
)

$root = Split-Path $PSScriptRoot -Parent
if (-not $Dll) { $Dll = Join-Path $root "dist\d3d12.dll" }

if (-not (Test-Path (Join-Path $GameDir "RDR.exe"))) {
    throw "RDR.exe not found in '$GameDir'. Pass -GameDir <path>."
}
if (-not (Test-Path $Dll)) {
    throw "Patch DLL not found: $Dll. Build it with scripts\build.ps1 first."
}

$target = Join-Path $GameDir "d3d12.dll"
if (Test-Path $target) {
    if (-not $Force) {
        throw "'$target' already exists. Use -Force to replace it (a timestamped .bak is kept)."
    }
    $bak = "$target.bak-$(Get-Date -Format yyyyMMdd-HHmmss)"
    Copy-Item $target $bak
    Write-Host "Previous d3d12.dll backed up to $bak"
}

Copy-Item $Dll $target -Force
Write-Host "Installed $target"
Write-Host "Launch RDR.exe normally. Delete that file to uninstall."

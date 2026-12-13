param(
    [string]$GameDir = "D:\Games\Red Dead Redemption"
)

$target = Join-Path $GameDir "d3d12.dll"
if (Test-Path $target) {
    Remove-Item $target -Force
    Write-Host "Removed $target. RDR.exe will use the system D3D12 runtime again."
} else {
    Write-Host "No d3d12.dll in '$GameDir' - nothing to remove."
}

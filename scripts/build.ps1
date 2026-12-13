param(
    [string]$Zig = "zig",
    [string]$Out
)

$root = Split-Path $PSScriptRoot -Parent
if (-not $Out) { $Out = Join-Path $root "dist\d3d12.dll" }
$src = Join-Path $root "src"

New-Item -ItemType Directory -Path (Split-Path $Out) -Force | Out-Null

Push-Location $src
try {
    & $Zig cc -target x86_64-windows-gnu -shared -O2 -ffreestanding -fno-builtin `
        -fshort-wchar -fno-stack-protector proxy.c proxy.def -o $Out
    if ($LASTEXITCODE -ne 0) { throw "zig cc failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
}

# Zig also emits linker artifacts next to the DLL; they are not needed.
$outDir = Split-Path $Out
foreach ($f in @([IO.Path]::ChangeExtension($Out, '.pdb'),
                 [IO.Path]::ChangeExtension($Out, '.lib'),
                 (Join-Path $outDir 'proxy.lib'))) {
    Remove-Item $f -Force -ErrorAction SilentlyContinue
}

$hash = (Get-FileHash $Out -Algorithm SHA256).Hash
Write-Host "Built $Out"
Write-Host "SHA256 $hash"

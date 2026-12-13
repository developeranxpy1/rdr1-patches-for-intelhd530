# Changelog

## 1.0.0 - 2026-12-13

First public release.

- App-local `d3d12.dll` proxy that forwards ordinals 99-117 to the system
  runtime.
- Depth resources are created typeless and DSV/SRV views get the matching
  typed formats, fixing `DXGI_ERROR_DEVICE_REMOVED` (`0x887A0005`,
  reason `0x887A0001`) when the game creates its second depth target.
- Typeless `D3D12_CLEAR_VALUE.Format` values are rewritten to their typed
  equivalents, fixing the later `E_INVALIDARG` (`0x80070057`) fatal check.
- `CreatePlacedResource` falls back to `CreateCommittedResource`, removing
  the game's dependence on the driver's placed-heap accounting.
- Portable logging to `%TEMP%\rdr_d3d12proxy.log`, disabled with
  `RDR_D3D12_LOG=0`.
- Verified playable on Intel HD Graphics 530 (driver 31.0.101.2115,
  Windows 11 10.0.26300) at 1280x720 Low.
- One-click `install.bat` / `uninstall.bat` and a prebuilt release zip.

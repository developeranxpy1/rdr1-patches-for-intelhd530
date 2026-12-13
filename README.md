# RDR1 D3D12 patch for Intel HD 530

An app-local `d3d12.dll` compatibility layer that lets **Red Dead Redemption**
(the 2024 PC port, `RDR.exe`) start and run on **Intel HD Graphics 530** and
similar Intel iGPUs whose driver trips over the game's depth-stencil setup.

No game file is modified. The patch is a single DLL placed next to `RDR.exe`
and is removed by deleting it.

Verified on this machine: intro, story gameplay, mission retry and the
graphics settings menu all work; a play session of over one hour ended with a
clean exit and **zero crash dumps**.

---

## The two bugs it works around

### 1. Device removed while creating the second depth target

With the stock runtime the game dies early with:

```
CreatePlacedResource(D24_UNORM_S8_UINT 1920x1080) -> 0x887A0005
  DXGI_ERROR_DEVICE_REMOVED, GetDeviceRemovedReason() = 0x887A0001
```

The game's error handler logs `D3D_ERROR_CHECK.HRESULT`, then deliberately
executes `mov byte ptr [3], 0x3E` (a guaranteed access violation) at
`RDR.exe+0xF897EF`.

The trigger is state dependent: two typed depth allocations in isolation
succeed, but in the game a typed depth resource followed by typed depth views
and then another depth target removes the device. Creating every depth
resource **typeless** and giving the DSV/SRV the matching typed formats fixes
this path.

### 2. `E_INVALIDARG` on the optimized clear value

Once the depth targets survived, the next crash was an `0x80070057`
(`E_INVALIDARG`) fatal check. The game passes `D3D12_CLEAR_VALUE.Format` as a
typeless format (e.g. `44` R24G8_TYPELESS). D3D12 rejects that:

| resource format | clear format | stock D3D12 | with patch |
|---|---|---|---|
| 44 | none | OK | OK |
| 44 | 45 (D24S8) | OK | OK |
| 44 | **44 (typeless)** | **E_INVALIDARG** | OK |
| 45 | 45 | OK | OK |
| 45 | **44 (typeless)** | **E_INVALIDARG** | OK |

The proxy rewrites typeless clear formats to their typed equivalent. Fully
reproducible with `tests/clear_value_test.exe`.

---

## How it works

`dist/d3d12.dll` is a ~250 KB proxy that:

1. Loads the real `C:\Windows\System32\d3d12.dll` and forwards **all** exports
   (ordinals 99-117, including `D3D12CreateDevice` at ordinal 101).
2. After `D3D12CreateDevice` succeeds, patches the device vtable (shared per
   process, up to 8 distinct vtables):
   - `CreateShaderResourceView` (slot 18): depth formats map to their
     colour-compatible SRV format (`19/20->21`, `39/40->41`, `44/45->46`,
     `54/55->56`).
   - `CreateDepthStencilView` (slot 21): typeless depth formats map to the
     typed DSV format (`19->20`, `39->40`, `44->45`, `54->55`).
   - `CreateCommittedResource` (slot 27) and `CreatePlacedResource` (slot 29):
     depth resources are created typeless (`20->19`, `40->39`, `45->44`,
     `55->54`); typeless clear formats are sanitized.
   - Placed resources are created as committed resources instead. The game's
     heap objects are left untouched; the committed resource ignores the heap
     offset.
3. Forwards everything else unchanged.

The full reverse-engineering notes, vtable map, crash analysis and the
`ID3D12Heap::GetDesc` ABI trap found along the way are in
[docs/technical-deep-dive.md](docs/technical-deep-dive.md).

---

## Install

Requirements:

- 64-bit Windows 10/11.
- Red Dead Redemption PC installed (tested with `RDR.exe` 1.0.40.49078035).
- No other `d3d12.dll` in the game folder.

### Prebuilt release (easiest)

Download the zip from
[Releases](https://github.com/developeranxpy1/rdr1-patches-for-intelhd530/releases),
extract it anywhere and run:

```bat
install.bat "D:\Games\Red Dead Redemption"
```

`install.bat` refuses to run without `RDR.exe`, keeps a timestamped `.bak` of
any existing `d3d12.dll`, and works in place if you drop the files straight
into the game folder. `uninstall.bat` removes the patch again.

### Scripted

```powershell
# build (only needed if you do not use the prebuilt dist\d3d12.dll)
powershell -ExecutionPolicy Bypass -File scripts\build.ps1

# install
powershell -ExecutionPolicy Bypass -File scripts\install.ps1 -GameDir "D:\Games\Red Dead Redemption"
```

`install.ps1` refuses to overwrite an existing `d3d12.dll` unless `-Force` is
given; with `-Force` it keeps a timestamped `.bak`.

### Manual

Copy `dist\d3d12.dll` to the folder that contains `RDR.exe` and rename it to
`d3d12.dll`:

```
D:\Games\Red Dead Redemption\
    RDR.exe
    d3d12.dll        <-- the patch
    ...
```

Launch the game normally (Steam/Rockstar launcher or `PlayRDR.exe`).

## Uninstall

```powershell
powershell -ExecutionPolicy Bypass -File scripts\uninstall.ps1 -GameDir "D:\Games\Red Dead Redemption"
```

or simply delete `d3d12.dll` from the game folder. The stock system runtime is
used again.

## Configuration

Environment variables read by the proxy:

| Variable | Effect |
|---|---|
| `RDR_D3D12_LOG=0` | Disable the debug log (recommended for normal play). |
| `RDR_D3D12_NOHOOK=1` | Load the proxy but do not patch the device. |
| `RDR_D3D12_WARP=1` | Create the device on the WARP software adapter instead. |

Log file: `%TEMP%\rdr_d3d12proxy.log` (capped at 20,000 lines).

## Tested configuration

| | |
|---|---|
| CPU | Intel Core i5-6500T |
| GPU | Intel HD Graphics 530, driver 31.0.101.2115 (2022-11-16) |
| RAM | 16 GB |
| OS | Windows 11 10.0.26300 |
| Game | `RDR.exe` 1.0.40.49078035, 39,684,584 bytes, SHA256 `22DEC23132DE9308B516F36CB68121687665AC79E3B7D7F790DA8A993CDD804E` |
| Settings | 1280x720, Low preset, VSync on, triple buffering on |
| GPU memory | ~1.8 GB shared (iGPU has 128 MB dedicated) |

## Performance

The HD 530 has 128 MB of dedicated VRAM and uses shared system memory, so keep
the resolution at 1280x720 (or lower) and the preset at Low. The commit-based
resource fallback also uses somewhat more memory than the game's native placed
allocations. On this machine the game is playable; it is not fast.

## Build from source

Zig 0.17.x, no other toolchain needed:

```powershell
zig cc -target x86_64-windows-gnu -shared -O2 -ffreestanding -fno-builtin `
    -fshort-wchar -fno-stack-protector proxy.c proxy.def -o d3d12.dll
```

or `scripts\build.ps1`. `-fshort-wchar` is required because the proxy uses
`WCHAR` without the MSVC CRT; the `.def` file is required for the ordinal
exports (Zig does not support MSVC's `/DEF:`).

## Repository layout

```
dist\d3d12.dll              prebuilt proxy (rename to d3d12.dll when installing)
src\proxy.c                 proxy source
src\proxy.def               export table (ordinals 99-117)
scripts\build.ps1|build.sh  build helper
scripts\install.ps1|.bat    install into the game folder
scripts\uninstall.ps1|.bat  remove from the game folder
tests\device_test.c         device / heap / placed-resource smoke test
tests\depth_test.c          two committed depth textures
tests\clear_value_test.c    typeless clear-value regression test
docs\technical-deep-dive.md reverse-engineering and design notes
docs\verification.md        test evidence and game-session log excerpts
```

## Known limitations

- The proxy targets the `ID3D12Device` vtable layout of the current D3D12
  runtime (slots listed above). A future runtime that changes those slots
  would need an update.
- Placed resources are backed by committed resources; real aliasing between
  placed resources is not reproduced. RDR1 does not rely on aliasing for the
  affected resources.
- `CreatePlacedResource1` and reserved/tiled resources are not hooked. They
  were not observed in RDR1's path.
- The fix is only useful on drivers that fail the same way. Other GPUs should
  not need it.

## License

MIT. This repository contains no game code or assets and does not bypass DRM.

# Technical deep dive

This document records how the patch was derived, what it hooks, and why. It is
aimed at anyone who needs to maintain it or port the idea to another game or
driver.

Everything below was observed on:

- Intel HD Graphics 530, driver `31.0.101.2115` (2022-11-16)
- Windows 11 `10.0.26300`
- `RDR.exe` `1.0.40.49078035` (39,684,584 bytes, SHA256
  `22DEC23132DE9308B516F36CB68121687665AC79E3B7D7F790DA8A993CDD804E`)
- D3D12 runtime from `C:\Windows\System32\d3d12.dll` / `D3D12Core.dll`

---

## 1. The failure as seen by the game

### 1.1 Device removed

The game creates its main depth targets with `CreatePlacedResource`:

```
heap:  size 0x2000000, type DEFAULT(1), flags 0x0
res:   TEXTURE2D 1920x1080, mips 1, format 45 (D24_UNORM_S8_UINT),
       flags 0x2 (ALLOW_DEPTH_STENCIL)
place #1 offset 0x0        -> S_OK
place #2 offset 0xB00000   -> 0x887A0005 (DXGI_ERROR_DEVICE_REMOVED)
GetDeviceRemovedReason()   -> 0x887A0001
```

`0x887A0001` is `DXGI_ERROR_DEVICE_REMOVED`'s "device removed" reason
(`DXGI_ERROR_DEVICE_HUNG` is `0x887A0006`, etc.).

The game's error check is not a graceful "show a message box" path. The
function at `RDR.exe+0xEF4D10` validates the HRESULT and returns
`0x80070057` if anything is wrong; the caller logs

```
D3D_ERROR_CHECK.HRESULT 0x887A0005
D3D_ERROR_CHECK.DEVICE_REMOVED_REASON 0x887A0001
```

then executes:

```
140F8BA1C   C6 04 25 03 00 00 00 3E   mov byte ptr [3], 0x3E
```

Writing to address `3` always faults, so the crash dump the game writes is
actually the result of its own fatal-error trap, not the D3D call. The same
trap appears at `RDR.exe+0xF897EF` in the first observed crash.

### 1.2 A second, independent failure

After the depth-resource remap (section 3.2) the game got much further, but
died with `Rsi=0x80070057` at another identical trap
(`RDR.exe+0xF8BA1C`). The proxy log showed the last failing call:

```
committed dim=3 w=128 h=128 depth=1 mips=1 fmt=44 rflags=0x2 hr=0x80070057
placed->committed FAIL ... same desc ... hr=0x80070057
placed-orig        ... same desc ... hr=0x80070057
```

A 128x128 depth creation with `D3D12_CLEAR_VALUE.Format = 44` (typeless) was
rejected by `CreateCommittedResource` itself. Reproduced in isolation:

```
desc=44 clear=0  -> S_OK
desc=44 clear=45 -> S_OK
desc=44 clear=44 -> E_INVALIDARG
desc=45 clear=45 -> S_OK
desc=45 clear=44 -> E_INVALIDARG
desc=45 clear=0  -> S_OK
```

So D3D12 requires the optimized clear value to use a typed format. The game
builds it from the resource's typeless format.

---

## 2. D3D12 on Windows: what actually gets loaded

`C:\Windows\System32\d3d12.dll` is a thin forwarder. The real implementation
lives in `D3D12Core.dll`, but the core only exports:

- `D3D12GetInterface`
- `D3D12SDKVersion`

`D3D12CreateDevice`, the PIX exports and the serializers are implemented in
`d3d12.dll` itself or forwarded through its export table. That is why an
app-local proxy must replace `d3d12.dll` (ordinal 101 = `D3D12CreateDevice`)
and cannot be a `D3D12Core.dll` proxy.

The D3D12 device is a COM object; all methods are dispatched through the
vtable returned by `Interface::lpVtbl`. The slots used by this patch:

| Slot | ID3D12Device method |
|---|---|
| 0-2 | `IUnknown::QueryInterface/AddRef/Release` |
| 3-6 | `ID3D12Object` (`GetPrivateData`, `SetPrivateData`, `SetPrivateDataInterface`, `SetName`) |
| 7 | `GetNodeCount` |
| 18 | `CreateShaderResourceView` |
| 21 | `CreateDepthStencilView` |
| 27 | `CreateCommittedResource` |
| 28 | `CreateHeap` |
| 29 | `CreatePlacedResource` |
| 37 | `GetDeviceRemovedReason` |

Notes from the actual build:

- `ID3D12Device` inherits `ID3D12Object` directly; `GetNodeCount` therefore
  sits at slot 7 (`QueryInterface`, `AddRef`, `Release`, four object methods,
  then `GetNodeCount`).
- The device vtable lives at `D3D12Core.dll+0x247078` (RVA) and is shared by
  all devices in the process in the observed build.
- `CreatePlacedResource`'s implementation starts at `D3D12Core.dll+0x5EEE0`.
- `ID3D12Heap::GetDesc` is slot 8 (IUnknown 3 + ID3D12Object 4 +
  `ID3D12DeviceChild::GetDevice` at 7).

### 2.1 The `GetDesc` ABI trap

The proxy reads the heap descriptor through the heap's vtable to recover the
heap properties. The first attempt crashed inside `D3D12Core.dll+0x81DB4`
with a read at `0x43`.

Cause: `GetDesc` is a **member function returning a 48-byte struct by value**.
The hidden first argument is the return buffer, `this` is the second argument:

```
void ID3D12Heap::GetDesc(D3D12_HEAP_DESC *out);   // thiscall-ish on x64:
                                                  // RCX = out, RDX = this
```

The call must be `gd(out, self)`, not `gd(self, out)`. Passing the arguments in
the wrong order made D3D12Core read a vtable pointer as a descriptor and
corrupted the heap object. After fixing the order, `D3D12_HEAP_DESC` must be
exactly 48 bytes: `u64 SizeInBytes`, five `u32` heap properties, four bytes of
padding, `u64 Alignment`, `u32 Flags`, four bytes of tail padding.

---

## 3. The proxy design

`src/proxy.c` is freestanding C (~23 KB source, no CRT):

1. `ProxyInit` loads `%SystemRoot%\System32\d3d12.dll` with
   `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)` to avoid re-entering
   itself, and resolves every export with `GetProcAddress`.
2. All 19 exports are forwarded. Ordinal 99 has no name; it is resolved by
   ordinal. `D3D12CreateDevice` forwards to the real runtime, then calls
   `install_hooks(device)`.
3. Hooks patch function pointers inside the device vtable after
   `VirtualProtect(PAGE_READWRITE)`. The originals are stored per distinct
   vtable pointer (the table supports 8), because the runtime can hand out
   per-device layered vtables.
4. The log is written to `%TEMP%\rdr_d3d12proxy.log`, one line per event,
   capped at 20,000 lines. `RDR_D3D12_LOG=0` disables it entirely.

`-fshort-wchar` is required because the code declares `WCHAR` as
`unsigned short` and calls wide-character APIs without the MSVC CRT. The `.def`
file is required because Zig's `cc` does not support MSVC's `/DEF:` flag; the
ordinal names/numbers are in `src/proxy.def`.

### 3.1 `CreatePlacedResource` -> `CreateCommittedResource`

The hook calls `ID3D12Heap::GetDesc` (slot 8) to obtain the heap properties,
then calls the real `CreateCommittedResource` (slot 27) with them. For the
game's default heaps this means `D3D12_HEAP_TYPE_DEFAULT`; upload/readback
heaps keep their `CPUPageProperty`/`MemoryPoolPreference` because the whole
`D3D12_HEAP_PROPERTIES` block is forwarded.

The resource `Alignment` field is zeroed; committed resources do not use it.
If the committed call fails, the hook logs the failure and falls back to the
real placed call, so the game still sees the original error rather than a
synthetic one.

This is a defensive measure. Isolation tests showed that two placed depth
resources can succeed on this driver, so placement alone is not the whole
story. Keeping the fallback removes the game's dependence on the driver's
placed-heap accounting and made the resource path deterministic while the
real bug (typed depth views) was tracked down.

### 3.2 Typeless depth resources

The decisive fix. Depth resources are created with the typeless format and
the views are typed:

| Typed depth format | Typeless resource | DSV format | SRV format |
|---|---|---|---|
| 20 `D32_FLOAT_S8X24_UINT` | 19 `R32G8X24_TYPELESS` | 20 | 21 `R32_FLOAT_X8X24_TYPELESS` |
| 40 `D32_FLOAT` | 39 `R32_TYPELESS` | 40 | 41 `R32_FLOAT` |
| 45 `D24_UNORM_S8_UINT` | 44 `R24G8_TYPELESS` | 45 | 46 `R24_UNORM_X8_TYPELESS` |
| 55 `D16_UNORM` | 54 `R16_TYPELESS` | 55 | 56 `R16_UNORM` |

`CreateShaderResourceView` (slot 18) and `CreateDepthStencilView` (slot 21)
receive pointers to `D3D12_SHADER_RESOURCE_VIEW_DESC` /
`D3D12_DEPTH_STENCIL_VIEW_DESC`. The proxy copies the descriptor to a local
buffer, rewrites `Format` (first `u32`), and calls the original. This is the
standard D3D12 pattern for depth textures and avoids the driver's
format-casting path that was removing the device.

### 3.3 Clear-value sanitization

`CreateCommittedResource` and `CreatePlacedResource` receive a pointer to
`D3D12_CLEAR_VALUE` (20 bytes: `Format` plus a 16-byte union). If `Format` is
a typeless depth format, it is rewritten to the typed equivalent before the
call:

```
19 -> 20
39 -> 40
44 -> 45
54 -> 55
```

This fixed the `E_INVALIDARG` fatal check described in section 1.2.

---

## 4. Reproducing and checking

`tests/` contains the three standalone tools used during development:

- `device_test.exe [dll] [--placed|--gameheap]` — device, buffer, heap and two
  placed depth textures.
- `depth_test.exe <format> [dll]` — two committed depth textures.
- `clear_value_test.exe [dll]` — the typeless clear-value matrix.

Against the stock runtime `clear_value_test.exe` fails exactly the two
typeless-clear cases; through the proxy all six pass. `device_test.exe
--gameheap` through the proxy also passes, with `GetDeviceRemovedReason()` at
`0x00000000`.

## 5. Rebuilding

```powershell
zig cc -target x86_64-windows-gnu -shared -O2 -ffreestanding -fno-builtin `
    -fshort-wchar -fno-stack-protector proxy.c proxy.def -o d3d12.dll
```

The resulting file is ~240 KB and must be named `d3d12.dll` next to `RDR.exe`.
It exports ordinals 99-117 so the game's import table resolves exactly as it
does against the system DLL.

## 6. Limitations / future work

- The vtable slots above are stable for the tested runtime. A runtime update
  that inserts methods before slot 37 would need the table updated.
- Only `ID3D12Device` is hooked. `ID3D12Device1`+ interfaces share the same
  object and vtable prefix, so their extra methods (e.g.
  `CreatePlacedResource1` at a later slot) are not intercepted.
- Real aliasing between placed resources is not emulated; each placement
  becomes an independent committed allocation. RDR1 does not use aliasing on
  the affected resources, but a different game might.
- The proxy does not hook `CreateReservedResource` or tiled-resource
  updates.
- Logging performs one `CreateFileW`/`WriteFile`/`CloseHandle` per line and is
  capped; leave it enabled only while debugging.

## 7. References

- Microsoft, `D3D12_RESOURCE_DESC`, `D3D12_HEAP_DESC`, `D3D12_CLEAR_VALUE`,
  `ID3D12Device` documentation.
- Wine `d3d12.idl` (used to confirm the 48-byte `D3D12_HEAP_DESC`, the heap
  IID `6b3b2502-6e51-45b3-90ee-9884265e8df3`, and the depth format values).
- The MSVC `d3d12.h` vtable ordering for `ID3D12Device`.

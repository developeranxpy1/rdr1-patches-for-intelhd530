# Tests

Standalone D3D12 smoke/reproduction tests used while developing the patch.
They do not need the game and do not touch game files.

Build all three (Zig 0.17.x):

```powershell
cd tests
zig cc -target x86_64-windows-gnu -O2 device_test.c -o device_test.exe
zig cc -target x86_64-windows-gnu -O2 depth_test.c -o depth_test.exe
zig cc -target x86_64-windows-gnu -O2 clear_value_test.c -o clear_value_test.exe
```

## device_test.exe

Creates a device, a committed buffer, a heap and (optionally) two placed
D24_UNORM_S8_UINT 1920x1080 depth textures in a 32 MB heap.

```powershell
.\device_test.exe                            # system runtime, committed path only
.\device_test.exe --placed                   # system runtime, RT/DS-only heap (0x84)
.\device_test.exe --gameheap                 # system runtime, heap flags 0x0 (like the game)
.\device_test.exe ..\dist\d3d12.dll --placed # proxy: placed falls back to committed
```

Expected through the proxy: `RESULT: PASS`, device removed reason `0x00000000`.

## depth_test.exe

Creates two committed 1920x1080 depth textures back to back.

```powershell
.\depth_test.exe 45                          # D24_UNORM_S8_UINT
.\depth_test.exe 44 ..\dist\d3d12.dll        # R24G8_TYPELESS through the proxy
```

This test shows that two typed depth allocations alone succeed; the in-game
failure is state dependent and involves the typed depth views, not the format
or the allocation on its own.

## clear_value_test.exe

Matrix of 128x128 depth creations with and without an optimized clear value.

```powershell
.\clear_value_test.exe                       # system runtime: 2 expected failures
.\clear_value_test.exe ..\dist\d3d12.dll     # proxy: 0 failures
```

On the unpatched system runtime these two cases fail with `0x80070057`
(E_INVALIDARG) because the clear value uses a typeless format:

| resource format | clear format | system32 | proxy |
|---|---|---|---|
| 44 R24G8_TYPELESS | none | OK | OK |
| 44 | 45 D24_UNORM_S8_UINT | OK | OK |
| 44 | 44 typeless | **E_INVALIDARG** | OK |
| 45 D24_UNORM_S8_UINT | 45 | OK | OK |
| 45 | 44 typeless | **E_INVALIDARG** | OK |
| 45 | none | OK | OK |

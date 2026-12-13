# Verification

All tests were run on the machine described in the README. The game was
launched with the patched `d3d12.dll` next to `RDR.exe`; no game file was
modified.

## Standalone API tests

### Proxy: placed-resource fallback

`tests\device_test.exe dist\d3d12.dll --placed`

```
D3D12CreateDevice hr=0x00000000
GetNodeCount=1
committed buffer hr=0x00000000
CreateHeap buffer hr=0x00000000
CreateHeap RT/DS hr=0x00000000
Placed D24S8 @0x0      hr=0x00000000 reason=0x00000000
Placed D24S8 @0xB00000 hr=0x00000000 reason=0x00000000
RESULT: PASS
```

Proxy log for the same run:

```
placed->committed OK off=0x0 heapSize=0x2000000 heapType=1 heapFlags=0x84 dim=3 w=1920 h=1080 fmt=45 ... hr=0x0
placed->committed OK off=0xb00000 heapSize=0x2000000 heapType=1 heapFlags=0x84 dim=3 w=1920 h=1080 fmt=45 ... hr=0x0
```

### Typeless clear value

Stock runtime, `tests\clear_value_test.exe`:

```
desc=44 clear=0  use=0 -> hr=0x00000000
desc=44 clear=45 use=1 -> hr=0x00000000
desc=44 clear=44 use=1 -> hr=0x80070057   <- E_INVALIDARG
desc=45 clear=45 use=1 -> hr=0x00000000
desc=45 clear=44 use=1 -> hr=0x80070057   <- E_INVALIDARG
desc=45 clear=0  use=0 -> hr=0x00000000
RESULT: FAIL (2 failures)
```

Proxy, `tests\clear_value_test.exe dist\d3d12.dll`:

```
desc=44 clear=0  use=0 -> hr=0x00000000
desc=44 clear=45 use=1 -> hr=0x00000000
desc=44 clear=44 use=1 -> hr=0x00000000
desc=45 clear=45 use=1 -> hr=0x00000000
desc=45 clear=44 use=1 -> hr=0x00000000
desc=45 clear=0  use=0 -> hr=0x00000000
RESULT: PASS (0 failures)
```

Proxy log excerpt for the clear-value run:

```
committed dim=3 w=128 h=128 depth=1 mips=1 fmt=44 ... clear=44->45 hr=0x0
```

## In-game verification

Launch: `22:04:30`, patched DLL `sha256 A65D1907...` (development build; the
repository `dist\d3d12.dll` is the same code with a portable log path).

| Time | Observation |
|---|---|
| +5 s | device created, hooks installed, ~1.1 GB RAM |
| +15 s | Rockstar/RDR intro logos, shader precompile screen |
| +60 s | `PRECOMPILING SHADERS...`, 2.3 GB RAM, 54-59 threads |
| +5 min | intro credits scene ("Art Department Director Joshua Bass") rendering |
| +10-13 min | story gameplay: John on horseback, "Two Crows", "Return to Jake" HUD |
| | mission fail screen ("You broke the law. Retry from Checkpoint") and retry |
| +23 min | graphics menu: 1280x720, Low preset, Video Memory 1011 / 7002 MB |
| ~1 h | process still responding, ~1.8 GB shared GPU memory |
| shutdown | clean exit; **no crash dump written after 22:04** |

The last crash dump before the fix is
`...\CrashLogs\reports\edc834b1-...dmp` at `22:01:34`, i.e. the build without
the clear-value sanitization. No dump was produced by the fixed build.

## Notes

- Two typed depth allocations in isolation do not remove the device
  (`tests\depth_test.exe 45` passes on the stock runtime). The removal happens
  in the game's full state, after typed depth views exist. The typeless
  resource + typed view remap is therefore the decisive change; the
  placed-to-committed fallback is a defensive measure.
- The game writes its own crash reports to
  `%APPDATA%\.1911\Red Dead Redemption\title\CrashLogs\reports`.
- The proxy log used during the session is `%TEMP%\rdr_d3d12proxy.log`
  (the development machine used a fixed temp path; the shipped build uses
  `%TEMP%`).

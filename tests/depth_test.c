/*
 * depth_test.exe - create two committed depth textures back to back and check
 * that the device survives.  Used to prove that format 45 (D24_UNORM_S8_UINT)
 * alone is not the problem on Intel HD 530.
 *
 * Build:
 *   zig cc -target x86_64-windows-gnu -O2 depth_test.c -o depth_test.exe
 *
 * Run:
 *   depth_test.exe 45
 *   depth_test.exe 44 ..\dist\d3d12.dll
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    UINT Type;
    UINT CPUPageProperty;
    UINT MemoryPoolPreference;
    UINT CreationNodeMask;
    UINT VisibleNodeMask;
} HEAP_PROPS;

typedef struct {
    UINT Dimension;
    UINT64 Alignment;
    UINT64 Width;
    UINT Height;
    UINT16 DepthOrArraySize;
    UINT16 MipLevels;
    UINT Format;
    UINT SampleCount;
    UINT SampleQuality;
    UINT Layout;
    UINT Flags;
} RES_DESC;

typedef HRESULT (WINAPI *PFN_CREATE_DEVICE)(void*, UINT, const GUID*, void**);
typedef UINT (WINAPI *PFN_REASON)(void*);
typedef HRESULT (WINAPI *PFN_COMMITTED)(void*, const HEAP_PROPS*, UINT, const RES_DESC*, UINT, const void*, const GUID*, void**);

static const GUID IID_Device = {0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID IID_Resource = {0x696442be,0xa72e,0x4059,{0xbc,0x79,0x5b,0x5c,0x98,0x04,0x0f,0xad}};

static void** vt(void* o) { return *(void***)o; }
static UINT reason(void* dev) { return ((PFN_REASON)vt(dev)[37])(dev); }

static const wchar_t* widen(const char* s, wchar_t* out, int n) {
    int i;
    for (i = 0; i < n - 1 && s[i]; i++) out[i] = (wchar_t)(unsigned char)s[i];
    out[i] = 0;
    return out;
}

int main(int argc, char** argv) {
    UINT fmt = argc > 1 ? (UINT)strtoul(argv[1], NULL, 0) : 45;
    const wchar_t* dll = L"C:\\Windows\\System32\\d3d12.dll";
    wchar_t pathbuf[512];
    if (argc > 2) dll = widen(argv[2], pathbuf, 512);

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("depth_test format=%u dll=%ls\n", fmt, dll);

    HMODULE h = LoadLibraryW(dll);
    if (!h) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    PFN_CREATE_DEVICE create = (PFN_CREATE_DEVICE)GetProcAddress(h, "D3D12CreateDevice");
    if (!create) { printf("no D3D12CreateDevice export\n"); return 1; }

    void* dev = NULL;
    HRESULT hr = create(NULL, 0xB000, &IID_Device, &dev);
    printf("D3D12CreateDevice hr=0x%08lX dev=%p\n", (unsigned long)hr, dev);
    if (FAILED(hr) || !dev) return 1;

    HEAP_PROPS hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = 1;
    hp.CreationNodeMask = 1;
    hp.VisibleNodeMask = 1;

    RES_DESC d;
    memset(&d, 0, sizeof(d));
    d.Dimension = 3;
    d.Width = 1920;
    d.Height = 1080;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = fmt;
    d.SampleCount = 1;
    d.Layout = 0;
    d.Flags = 2;               /* D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL */

    int i, failures = 0;
    for (i = 1; i <= 2; i++) {
        void* res = NULL;
        hr = ((PFN_COMMITTED)vt(dev)[27])(dev, &hp, 0, &d, 0, NULL, &IID_Resource, &res);
        printf("committed depth #%d fmt=%u hr=0x%08lX res=%p reason=0x%08X\n",
               i, fmt, (unsigned long)hr, res, reason(dev));
        if (FAILED(hr)) { failures++; break; }
    }

    printf("RESULT: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

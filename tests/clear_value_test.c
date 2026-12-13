/*
 * clear_value_test.exe - regression test for the second HD 530 bug:
 * D3D12 rejects a typeless D3D12_CLEAR_VALUE.Format with E_INVALIDARG.
 *
 * Cases (128x128 depth texture, ALLOW_DEPTH_STENCIL):
 *   desc format 44 (R24G8_TYPELESS) / clear none  -> OK on system runtime
 *   desc format 44 / clear 45 (D24S8)            -> OK on system runtime
 *   desc format 44 / clear 44 (typeless)         -> E_INVALIDARG on system runtime
 *   desc format 45 / clear 45                    -> OK on system runtime
 *   desc format 45 / clear 44 (typeless)         -> E_INVALIDARG on system runtime
 *   desc format 45 / clear none                  -> OK on system runtime
 *
 * Through the proxy all six cases must succeed, because the clear format is
 * rewritten to its typed equivalent and depth resources are created typeless.
 *
 * Build:
 *   zig cc -target x86_64-windows-gnu -O2 clear_value_test.c -o clear_value_test.exe
 *
 * Run:
 *   clear_value_test.exe                          (system32: showcases the bug)
 *   clear_value_test.exe ..\dist\d3d12.dll        (proxy: all cases must pass)
 */

#include <windows.h>
#include <stdio.h>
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

typedef struct {
    UINT Format;
    union {
        FLOAT Color[4];
        struct { FLOAT Depth; UINT8 Stencil; };
    };
} CLEAR_VALUE;

typedef HRESULT (WINAPI *PFN_CREATE_DEVICE)(void*, UINT, const GUID*, void**);
typedef HRESULT (WINAPI *PFN_COMMITTED)(void*, const HEAP_PROPS*, UINT, const RES_DESC*, UINT, const void*, const GUID*, void**);
typedef UINT (WINAPI *PFN_REASON)(void*);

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
    const wchar_t* dll = L"C:\\Windows\\System32\\d3d12.dll";
    wchar_t pathbuf[512];
    if (argc > 1) dll = widen(argv[1], pathbuf, 512);

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("clear_value_test dll=%ls\n", dll);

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
    d.Width = 128;
    d.Height = 128;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleCount = 1;
    d.Layout = 0;
    d.Flags = 2;

    struct { UINT dfmt; UINT cfmt; int useclear; } cases[] = {
        {44, 0,  0}, {44, 45, 1}, {44, 44, 1},
        {45, 45, 1}, {45, 44, 1}, {45, 0,  0},
    };
    int i, failures = 0;

    for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        d.Format = cases[i].dfmt;
        CLEAR_VALUE cv;
        memset(&cv, 0, sizeof(cv));
        cv.Format = cases[i].cfmt;
        cv.Depth = 1.0f;

        void* res = NULL;
        hr = ((PFN_COMMITTED)vt(dev)[27])(dev, &hp, 0, &d, 0,
                                          cases[i].useclear ? &cv : NULL, &IID_Resource, &res);
        printf("desc=%u clear=%-2u use=%d -> hr=0x%08lX res=%p reason=0x%08X\n",
               cases[i].dfmt, cases[i].cfmt, cases[i].useclear,
               (unsigned long)hr, res, reason(dev));
        if (FAILED(hr)) failures++;
    }

    printf("RESULT: %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

/*
 * device_test.exe - standalone D3D12 smoke test used while developing the fix.
 *
 * It loads a d3d12.dll (system one by default), creates a D3D12 device and
 * exercises the resource paths the proxy touches:
 *   - CreateCommittedResource for a buffer
 *   - CreateHeap (IID_ID3D12Heap)
 *   - optionally, two placed D24_UNORM_S8_UINT depth textures in a 32 MB
 *     ALLOW_ONLY_RT_DS_TEXTURES heap (the exact call that failed on HD 530)
 *
 * Build:
 *   zig cc -target x86_64-windows-gnu -O2 device_test.c -o device_test.exe
 *
 * Run:
 *   device_test.exe                            (system32 d3d12.dll)
 *   device_test.exe --placed                    (system32, RT/DS-only heap)
 *   device_test.exe --gameheap                  (system32, heap flags 0x0 like the game)
 *   device_test.exe ..\dist\d3d12.dll           (our proxy)
 *   device_test.exe ..\dist\d3d12.dll --placed  (our proxy, placed path)
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    UINT Type;
    UINT CPUPageProperty;
    UINT MemoryPoolPreference;
    UINT CreationNodeMask;
    UINT VisibleNodeMask;
} HEAP_PROPS;

typedef struct {
    UINT64 SizeInBytes;
    HEAP_PROPS Properties;
    UINT64 Alignment;
    UINT Flags;
} HEAP_DESC;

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
typedef UINT (WINAPI *PFN_NODECOUNT)(void*);
typedef UINT (WINAPI *PFN_REASON)(void*);
typedef HRESULT (WINAPI *PFN_COMMITTED)(void*, const HEAP_PROPS*, UINT, const RES_DESC*, UINT, const void*, const GUID*, void**);
typedef HRESULT (WINAPI *PFN_CREATEHEAP)(void*, const HEAP_DESC*, const GUID*, void**);
typedef HRESULT (WINAPI *PFN_PLACED)(void*, void*, UINT64, const RES_DESC*, UINT, const void*, const GUID*, void**);

static const GUID IID_Device = {0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID IID_Resource = {0x696442be,0xa72e,0x4059,{0xbc,0x79,0x5b,0x5c,0x98,0x04,0x0f,0xad}};
static const GUID IID_Heap = {0x6b3b2502,0x6e51,0x45b3,{0x90,0xee,0x98,0x84,0x26,0x5e,0x8d,0xf3}};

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
    int placed = 0;
    int gameheap = 0;
    int i;
    int failures = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--placed") == 0) placed = 1;
        else if (strcmp(argv[i], "--gameheap") == 0) { placed = 1; gameheap = 1; }
        else dll = widen(argv[i], pathbuf, 512);
    }

    printf("dll=%ls placed=%d\n", dll, placed);
    HMODULE h = LoadLibraryW(dll);
    if (!h) { printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    PFN_CREATE_DEVICE create = (PFN_CREATE_DEVICE)GetProcAddress(h, "D3D12CreateDevice");
    if (!create) { printf("no D3D12CreateDevice export\n"); return 1; }

    void* dev = NULL;
    HRESULT hr = create(NULL, 0xB000, &IID_Device, &dev);
    printf("D3D12CreateDevice hr=0x%08lX dev=%p\n", (unsigned long)hr, dev);
    if (FAILED(hr) || !dev) return 1;
    printf("GetNodeCount=%u\n", ((PFN_NODECOUNT)vt(dev)[7])(dev));

    RES_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.Dimension = 1;          /* D3D12_RESOURCE_DIMENSION_BUFFER */
    bd.Width = 0x10000;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.Format = 0;             /* DXGI_FORMAT_UNKNOWN */
    bd.SampleCount = 1;
    bd.Layout = 1;             /* D3D12_TEXTURE_LAYOUT_ROW_MAJOR */

    HEAP_PROPS hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = 1;               /* D3D12_HEAP_TYPE_DEFAULT */
    hp.CreationNodeMask = 1;
    hp.VisibleNodeMask = 1;

    void* res = NULL;
    hr = ((PFN_COMMITTED)vt(dev)[27])(dev, &hp, 0, &bd, 0, NULL, &IID_Resource, &res);
    printf("committed buffer hr=0x%08lX res=%p\n", (unsigned long)hr, res);
    if (FAILED(hr)) failures++;

    HEAP_DESC hd;
    memset(&hd, 0, sizeof(hd));
    hd.SizeInBytes = 0x100000;
    hd.Properties = hp;
    hd.Flags = 0;
    void* heap = NULL;
    hr = ((PFN_CREATEHEAP)vt(dev)[28])(dev, &hd, &IID_Heap, &heap);
    printf("CreateHeap buffer hr=0x%08lX heap=%p\n", (unsigned long)hr, heap);
    if (FAILED(hr)) failures++;

    if (placed) {
        HEAP_DESC hdt;
        memset(&hdt, 0, sizeof(hdt));
        hdt.SizeInBytes = 0x2000000;
        hdt.Properties = hp;
        hdt.Flags = gameheap ? 0 : 0x84; /* game heap used 0x0; RT/DS-only test uses 0x84 */
        void* heapt = NULL;
        hr = ((PFN_CREATEHEAP)vt(dev)[28])(dev, &hdt, &IID_Heap, &heapt);
        printf("CreateHeap RT/DS hr=0x%08lX heap=%p\n", (unsigned long)hr, heapt);
        if (FAILED(hr)) failures++;

        if (heapt) {
            RES_DESC dd;
            memset(&dd, 0, sizeof(dd));
            dd.Dimension = 3;  /* D3D12_RESOURCE_DIMENSION_TEXTURE2D */
            dd.Width = 1920;
            dd.Height = 1080;
            dd.DepthOrArraySize = 1;
            dd.MipLevels = 1;
            dd.Format = 45;    /* DXGI_FORMAT_D24_UNORM_S8_UINT */
            dd.SampleCount = 1;
            dd.Layout = 0;     /* D3D12_TEXTURE_LAYOUT_UNKNOWN */
            dd.Flags = 2;      /* D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL */
            void* ds1 = NULL;
            hr = ((PFN_PLACED)vt(dev)[29])(dev, heapt, 0, &dd, 0, NULL, &IID_Resource, &ds1);
            printf("Placed D24S8 @0x0      hr=0x%08lX res=%p reason=0x%08X\n", (unsigned long)hr, ds1, reason(dev));
            if (FAILED(hr)) failures++;
            void* ds2 = NULL;
            hr = ((PFN_PLACED)vt(dev)[29])(dev, heapt, 0xB00000, &dd, 0, NULL, &IID_Resource, &ds2);
            printf("Placed D24S8 @0xB00000 hr=0x%08lX res=%p reason=0x%08X\n", (unsigned long)hr, ds2, reason(dev));
            if (FAILED(hr)) failures++;
        }
    }

    printf("device removed reason=0x%08X\n", reason(dev));
    printf("RESULT: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

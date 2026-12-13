/*
 * App-local d3d12.dll proxy for Red Dead Redemption (RDR1 PC port).
 *
 * Why: the game creates depth-stencil targets with CreatePlacedResource on
 * Intel HD 530 (driver 31.0.101.2115).  The driver returns 0x887A0005
 * (DXGI_ERROR_DEVICE_REMOVED) on the second placed depth resource; the game
 * then deliberately faults.  This proxy loads the real system d3d12.dll,
 * and after D3D12CreateDevice succeeds it patches the device vtable so
 * CreatePlacedResource falls back to CreateCommittedResource.
 *
 * Optional env vars:
 *   RDR_D3D12_NOHOOK=1  disable the placed-resource redirect
 *   RDR_D3D12_WARP=1    create the device on the WARP (software) adapter
 *   RDR_D3D12_LOG=0     disable logging
 *
 * Log: %TEMP%\rdr_d3d12proxy.log
 */

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long i32;
typedef int BOOL;
typedef void* HANDLE;
typedef unsigned long long SIZE_T;
typedef unsigned short WCHAR;

#define WINAPI __stdcall
#define DLLIMPORT __declspec(dllimport)
#define TRUE 1
#define FALSE 0

typedef struct { u32 Data1; u16 Data2; u16 Data3; u8 Data4[8]; } GUID;

typedef struct {
    u32 Type;
    u32 CPUPageProperty;
    u32 MemoryPoolPreference;
    u32 CreationNodeMask;
    u32 VisibleNodeMask;
} HEAP_PROPS;

typedef struct {
    u64 SizeInBytes;
    HEAP_PROPS Properties;   /* 20 bytes at offset 8 */
    u32 Pad0;                /* align Alignment to 8 */
    u64 Alignment;           /* offset 32 */
    u32 Flags;               /* offset 40 */
    u32 Pad1;
} HEAP_DESC;                 /* sizeof == 48, matches Windows ABI */

typedef struct {
    u32 Dimension;
    u32 Pad;
    u64 Alignment;
    u64 Width;
    u32 Height;
    u16 DepthOrArraySize;
    u16 MipLevels;
    u32 Format;
    u32 SampleCount;
    u32 SampleQuality;
    u32 Layout;
    u32 Flags;
} RES_DESC;

/* kernel32 */
DLLIMPORT HANDLE WINAPI LoadLibraryExW(const WCHAR*, HANDLE, u32);
DLLIMPORT void* WINAPI GetProcAddress(HANDLE, const char*);
DLLIMPORT u32 WINAPI GetSystemDirectoryW(WCHAR*, u32);
DLLIMPORT u32 WINAPI GetTempPathW(u32, WCHAR*);
DLLIMPORT BOOL WINAPI VirtualProtect(void*, SIZE_T, u32, u32*);
DLLIMPORT HANDLE WINAPI CreateFileW(const WCHAR*, u32, u32, void*, u32, u32, HANDLE);
DLLIMPORT BOOL WINAPI WriteFile(HANDLE, const void*, u32, u32*, void*);
DLLIMPORT BOOL WINAPI CloseHandle(HANDLE);
DLLIMPORT u32 WINAPI GetEnvironmentVariableW(const WCHAR*, WCHAR*, u32);
DLLIMPORT void WINAPI OutputDebugStringA(const char*);

/* freestanding helpers (avoid CRT dependency) */
void* memcpy(void* d, const void* s, SIZE_T n) {
    u8* dd = (u8*)d; const u8* ss = (const u8*)s;
    while (n--) *dd++ = *ss++;
    return d;
}
void* memset(void* d, int v, SIZE_T n) {
    u8* dd = (u8*)d;
    while (n--) *dd++ = (u8)v;
    return d;
}

static u32 wlen(const WCHAR* s) { u32 n = 0; while (s[n]) n++; return n; }

/* ---------------- logging ---------------- */

static WCHAR g_logPath[300];
static int g_logInit = 0;
static int g_logEnabled = 1;
static u32 g_placedCalls = 0;
static u32 g_logLines = 0;

static int env_is(const WCHAR* name, WCHAR ch) {
    WCHAR b[8];
    u32 n = GetEnvironmentVariableW(name, b, 8);
    return n > 0 && (b[0] == ch || b[0] == (ch + 32));
}

static void log_init(void) {
    if (g_logInit) return;
    g_logInit = 1;
    if (env_is(L"RDR_D3D12_LOG", L'0')) { g_logEnabled = 0; return; }
    u32 n = GetTempPathW(260, g_logPath);
    if (n == 0 || n >= 260) {
        const WCHAR* fb = L"C:\\rdr_d3d12proxy.log";
        u32 i;
        for (i = 0; i <= wlen(fb); i++) g_logPath[i] = fb[i];
        return;
    }
    const WCHAR* file = L"rdr_d3d12proxy.log";
    u32 i;
    for (i = 0; i <= wlen(file); i++) g_logPath[n + i] = file[i];
}

typedef struct { char buf[768]; u32 n; } SB;

static void sb_ch(SB* s, char c) { if (s->n < 767) s->buf[s->n++] = c; }
static void sb_str(SB* s, const char* t) { while (*t) sb_ch(s, *t++); }
static void sb_hex(SB* s, u64 v) {
    char t[16]; int k = 0;
    if (!v) { sb_ch(s, '0'); return; }
    while (v) { u32 d = (u32)(v & 15); t[k++] = (char)(d < 10 ? ('0' + d) : ('a' + d - 10)); v >>= 4; }
    while (k) sb_ch(s, t[--k]);
}
static void sb_dec(SB* s, u32 v) {
    char t[12]; int k = 0;
    if (!v) { sb_ch(s, '0'); return; }
    while (v) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k) sb_ch(s, t[--k]);
}
static void sb_end(SB* s) {
    sb_ch(s, '\n');
    if (!g_logEnabled) return;
    log_init();
    if (!g_logEnabled) return;
    HANDLE h = CreateFileW(g_logPath, 0x4 /*FILE_APPEND_DATA*/, 0x3 /*FILE_SHARE_READ|WRITE*/,
                           (void*)0, 4 /*OPEN_ALWAYS*/, 0x80 /*NORMAL*/, (HANDLE)0);
    if (h == (HANDLE)(long long)-1) return;
    u32 wrote = 0;
    WriteFile(h, s->buf, s->n, &wrote, (void*)0);
    CloseHandle(h);
}

static void log_str(const char* t) { SB s; s.n = 0; sb_str(&s, t); sb_end(&s); }

/* ---------------- real d3d12.dll ---------------- */

static HANDLE g_realD3D12 = 0;

static void ensure_real(void) {
    if (g_realD3D12) return;
    WCHAR p[300];
    u32 n = GetSystemDirectoryW(p, 260);
    if (n == 0 || n > 250) { log_str("proxy: GetSystemDirectory failed"); return; }
    const WCHAR* fn = L"\\d3d12.dll";
    u32 i;
    for (i = 0; i <= wlen(fn); i++) p[n + i] = fn[i];
    g_realD3D12 = LoadLibraryExW(p, (HANDLE)0, 0x800 /*LOAD_LIBRARY_SEARCH_SYSTEM32*/);
    if (!g_realD3D12) log_str("proxy: failed to load system32\\d3d12.dll");
    else log_str("proxy: loaded system32\\d3d12.dll");
}

typedef i32 (WINAPI *PFN_CREATE_DEVICE)(void*, u32, const GUID*, void**);
typedef u64 (WINAPI *GEN8)(u64, u64, u64, u64, u64, u64, u64, u64);

static u64 forward(const char* name, u64 a, u64 b, u64 c, u64 d,
                   u64 e, u64 f, u64 g, u64 h) {
    ensure_real();
    if (!g_realD3D12) return 0x80004005ULL;
    GEN8 fn = (GEN8)GetProcAddress(g_realD3D12, name);
    if (!fn) {
        SB s; s.n = 0; sb_str(&s, "proxy: missing export "); sb_str(&s, name); sb_end(&s);
        return 0x80004005ULL;
    }
    return fn(a, b, c, d, e, f, g, h);
}

static u64 forward_ord(u32 ord, u64 a, u64 b, u64 c, u64 d,
                       u64 e, u64 f, u64 g, u64 h) {
    ensure_real();
    if (!g_realD3D12) return 0x80004005ULL;
    GEN8 fn = (GEN8)GetProcAddress(g_realD3D12, (const char*)(u64)ord);
    if (!fn) return 0x80004005ULL;
    return fn(a, b, c, d, e, f, g, h);
}

/* ---------------- D3D12 depth-format workaround hooks ---------------- */

typedef i32 (WINAPI *PFN_PLACED)(void*, void*, u64, const RES_DESC*, u32, const void*, const GUID*, void**);
typedef i32 (WINAPI *PFN_COMMITTED)(void*, const HEAP_PROPS*, u32, const RES_DESC*, u32, const void*, const GUID*, void**);
typedef void (WINAPI *PFN_GETDESC)(void* self, HEAP_DESC* desc);
typedef void (WINAPI *PFN_VIEW)(void*, void*, const void*, u64);
typedef u32 (WINAPI *PFN_REASON)(void*);
typedef i32 (WINAPI *PFN_CREATEHEAP)(void*, const HEAP_DESC*, const GUID*, void**);

#define MAX_VTABLES 8
typedef struct {
    void* vt;
    PFN_PLACED placed;
    PFN_COMMITTED committed;
    PFN_VIEW srv;
    PFN_VIEW dsv;
    PFN_CREATEHEAP createHeap;
} VT_HOOK;

static VT_HOOK g_hooks[MAX_VTABLES];
static int g_hookCount = 0;

static VT_HOOK* find_hook(void* self) {
    void** vt = *(void***)self;
    int i;
    for (i = 0; i < g_hookCount; i++) {
        if (g_hooks[i].vt == (void*)vt) return &g_hooks[i];
    }
    return 0;
}

static u32 device_reason(void* self) {
    void** vt = *(void***)self;
    PFN_REASON f = (PFN_REASON)vt[37];
    return f ? f(self) : 0;
}

/* Intel HD 530 rejects some typed-depth resource/view combinations.
   Create depth resources as typeless and restore the typed formats on views:
     20<->19, 40<->39, 45<->44, 55<->54  (resource -> typeless)
     19->20, 39->40, 44->45, 54->55       (DSV -> typed)
     19/20->21, 39/40->41, 44/45->46, 54/55->56 (SRV -> colour-compatible) */
static u32 remap_resource_format(u32 f) {
    if (f == 20 || f == 40 || f == 45 || f == 55) return f - 1;
    return f;
}
static u32 remap_dsv_format(u32 f) {
    if (f == 19 || f == 39 || f == 44 || f == 54) return f + 1;
    return f;
}
static u32 remap_srv_format(u32 f) {
    switch (f) {
    case 19: case 20: return 21;
    case 39: case 40: return 41;
    case 44: case 45: return 46;
    case 54: case 55: return 56;
    }
    return f;
}

/* D3D12 rejects typeless formats in D3D12_CLEAR_VALUE with E_INVALIDARG.
   The game passes the resource's typeless depth format there, so swap in the
   typed depth equivalent (verified: typeless desc + typed clear is valid). */
static u32 remap_clear_format(u32 f) {
    switch (f) {
    case 19: return 20;
    case 39: return 40;
    case 44: return 45;
    case 54: return 55;
    }
    return f;
}

/* D3D12_CLEAR_VALUE is 20 bytes (format + 4 floats / depth+stencil). */
static const void* sanitize_clear(const void* clear, u8* local, u32* from, u32* to) {
    *from = 0; *to = 0;
    if (!clear) return 0;
    memcpy(local, clear, 20);
    *from = *(u32*)local;
    *to = remap_clear_format(*from);
    if (*to != *from) *(u32*)local = *to;
    return local;
}

static void log_placed(const char* tag, u64 offset, HEAP_DESC* hd, int haveHeap,
                       const RES_DESC* d, i32 hr) {
    if (g_logLines > 20000) return;
    g_logLines++;
    SB s; s.n = 0;
    sb_str(&s, tag);
    sb_str(&s, " off=0x"); sb_hex(&s, offset);
    if (haveHeap) {
        sb_str(&s, " heapSize=0x"); sb_hex(&s, hd->SizeInBytes);
        sb_str(&s, " heapType="); sb_dec(&s, hd->Properties.Type);
        sb_str(&s, " heapFlags=0x"); sb_hex(&s, hd->Flags);
    } else {
        sb_str(&s, " heap=?");
    }
    if (d) {
        sb_str(&s, " dim="); sb_dec(&s, d->Dimension);
        sb_str(&s, " w="); sb_dec(&s, (u32)d->Width);
        sb_str(&s, " h="); sb_dec(&s, d->Height);
        sb_str(&s, " depth="); sb_dec(&s, d->DepthOrArraySize);
        sb_str(&s, " mips="); sb_dec(&s, d->MipLevels);
        sb_str(&s, " fmt="); sb_dec(&s, d->Format);
        sb_str(&s, " samples="); sb_dec(&s, d->SampleCount);
        sb_str(&s, " rflags=0x"); sb_hex(&s, d->Flags);
    }
    sb_str(&s, " hr=0x"); sb_hex(&s, (u32)hr);
    sb_end(&s);
}

static void log_committed(const RES_DESC* d, u32 from, u32 to, u32 cfrom, u32 cto, i32 hr) {
    if (g_logLines > 20000) return;
    g_logLines++;
    SB s; s.n = 0;
    sb_str(&s, "committed");
    if (d) {
        sb_str(&s, " dim="); sb_dec(&s, d->Dimension);
        sb_str(&s, " w="); sb_dec(&s, (u32)d->Width);
        sb_str(&s, " h="); sb_dec(&s, d->Height);
        sb_str(&s, " depth="); sb_dec(&s, d->DepthOrArraySize);
        sb_str(&s, " mips="); sb_dec(&s, d->MipLevels);
        sb_str(&s, " fmt="); sb_dec(&s, from);
        if (to != from) { sb_str(&s, "->"); sb_dec(&s, to); }
        sb_str(&s, " rflags=0x"); sb_hex(&s, d->Flags);
    }
    if (cfrom) {
        sb_str(&s, " clear="); sb_dec(&s, cfrom);
        if (cto != cfrom) { sb_str(&s, "->"); sb_dec(&s, cto); }
    }
    sb_str(&s, " hr=0x"); sb_hex(&s, (u32)hr);
    sb_end(&s);
}

static void log_view(const char* tag, const void* res, u32 from, u32 to, u32 reason) {
    if (g_logLines > 20000) return;
    g_logLines++;
    SB s; s.n = 0;
    sb_str(&s, tag);
    sb_str(&s, " res="); sb_hex(&s, (u64)res);
    if (from) {
        sb_str(&s, " fmt="); sb_dec(&s, from);
        if (to != from) { sb_str(&s, "->"); sb_dec(&s, to); }
    }
    sb_str(&s, " reason=0x"); sb_hex(&s, reason);
    sb_end(&s);
}

static i32 WINAPI HookCommitted(void* self, const HEAP_PROPS* hp, u32 hflags,
                                const RES_DESC* desc, u32 state, const void* clear,
                                const GUID* riid, void** out) {
    RES_DESC local;
    u8 clocal[20];
    const RES_DESC* d = desc;
    u32 from = 0, to = 0, cfrom = 0, cto = 0;
    VT_HOOK* e = find_hook(self);
    if (!e || !e->committed) return (i32)0x80004005;
    if (desc) {
        memcpy(&local, desc, sizeof(local));
        from = local.Format;
        to = remap_resource_format(from);
        local.Format = to;
        d = &local;
    }
    {
        const void* c = sanitize_clear(clear, clocal, &cfrom, &cto);
        i32 hr = e->committed(self, hp, hflags, d, state, c, riid, out);
        log_committed(d, from, to, cfrom, cto, hr);
        return hr;
    }
}

static void WINAPI HookSRV(void* self, void* res, const void* desc, u64 handle) {
    u8 local[32];
    const void* d = desc;
    u32 from = 0, to = 0;
    VT_HOOK* e = find_hook(self);
    if (desc) {
        memcpy(local, desc, sizeof(local));
        from = *(u32*)local;
        to = remap_srv_format(from);
        *(u32*)local = to;
        d = local;
    }
    if (e && e->srv) e->srv(self, res, d, handle);
    log_view("srv", res, from, to, device_reason(self));
}

static void WINAPI HookDSV(void* self, void* res, const void* desc, u64 handle) {
    u8 local[32];
    const void* d = desc;
    u32 from = 0, to = 0;
    VT_HOOK* e = find_hook(self);
    if (desc) {
        memcpy(local, desc, sizeof(local));
        from = *(u32*)local;
        to = remap_dsv_format(from);
        *(u32*)local = to;
        d = local;
    }
    if (e && e->dsv) e->dsv(self, res, d, handle);
    log_view("dsv", res, from, to, device_reason(self));
}

static i32 WINAPI HookPlaced(void* self, void* heap, u64 offset, const RES_DESC* desc,
                             u32 state, const void* clear, const GUID* riid, void** out) {
    HEAP_DESC hd;
    int haveHeap = 0;
    RES_DESC local;
    u8 clocal[20];
    u32 cfrom = 0, cto = 0;
    const RES_DESC* d = desc;

    memset(&hd, 0, sizeof(hd));
    if (heap) {
        void** hv = *(void***)heap;
        if (hv && hv[8]) {
            PFN_GETDESC gd = (PFN_GETDESC)hv[8];
            gd(heap, &hd);
            haveHeap = 1;
        }
    }
    if (desc) {
        memcpy(&local, desc, sizeof(local));
        if (local.Alignment) local.Alignment = 0;
        local.Format = remap_resource_format(local.Format);
        d = &local;
    }
    {
        const void* c = sanitize_clear(clear, clocal, &cfrom, &cto);

        if (haveHeap && hd.Properties.Type >= 1 && hd.Properties.Type <= 3) {
            void** dv = *(void***)self;
            PFN_COMMITTED cr = (PFN_COMMITTED)dv[27];
            i32 hr = cr(self, &hd.Properties, 0, d, state, c, riid, out);
            if (hr >= 0) {
                log_placed("placed->committed OK", offset, &hd, haveHeap, desc, hr);
                return hr;
            }
            log_placed("placed->committed FAIL", offset, &hd, haveHeap, desc, hr);
        }

        {
            VT_HOOK* e = find_hook(self);
            PFN_PLACED orig = e ? e->placed : 0;
            if (!orig) {
                log_placed("placed-orig MISSING", offset, &hd, haveHeap, desc, (i32)0x80004005);
                return (i32)0x80004005;
            }
            i32 hr = orig(self, heap, offset, desc, state, c, riid, out);
            log_placed("placed-orig", offset, &hd, haveHeap, desc, hr);
            return hr;
        }
    }
}

static i32 WINAPI HookCreateHeap(void* self, const HEAP_DESC* hd, const GUID* riid, void** out) {
    VT_HOOK* e = find_hook(self);
    if (!e || !e->createHeap) return (i32)0x80004005;
    i32 hr = e->createHeap(self, hd, riid, out);
    if (hr < 0 && g_logLines <= 20000) {
        g_logLines++;
        SB s; s.n = 0;
        sb_str(&s, "createheap FAIL size=0x"); sb_hex(&s, hd ? hd->SizeInBytes : 0);
        sb_str(&s, " type="); sb_dec(&s, hd ? hd->Properties.Type : 0);
        sb_str(&s, " flags=0x"); sb_hex(&s, hd ? hd->Flags : 0);
        sb_str(&s, " hr=0x"); sb_hex(&s, (u32)hr);
        sb_end(&s);
    }
    return hr;
}

static void patch_slot(void** slot, void* fn) {
    u32 old = 0;
    if (!VirtualProtect(slot, sizeof(void*), 0x04 /*PAGE_READWRITE*/, &old)) return;
    *slot = fn;
    VirtualProtect(slot, sizeof(void*), old, &old);
}

static void install_hooks(void* device) {
    if (env_is(L"RDR_D3D12_NOHOOK", L'1')) { log_str("proxy: hook disabled by env"); return; }
    if (env_is(L"RDR_D3D12_WARP", L'1')) { log_str("proxy: WARP mode, hooks skipped"); return; }
    void** vt = *(void***)device;
    if (!vt) { log_str("proxy: null vtable"); return; }
    {
        int i;
        for (i = 0; i < g_hookCount; i++) {
            if (g_hooks[i].vt == (void*)vt) return; /* already patched */
        }
    }
    if (g_hookCount >= MAX_VTABLES) { log_str("proxy: vtable table full"); return; }
    VT_HOOK* e = &g_hooks[g_hookCount];
    e->vt = (void*)vt;
    e->srv = (PFN_VIEW)vt[18];
    e->dsv = (PFN_VIEW)vt[21];
    e->createHeap = (PFN_CREATEHEAP)vt[28];
    e->committed = (PFN_COMMITTED)vt[27];
    e->placed = (PFN_PLACED)vt[29];
    patch_slot(&vt[18], (void*)&HookSRV);
    patch_slot(&vt[21], (void*)&HookDSV);
    patch_slot(&vt[28], (void*)&HookCreateHeap);
    patch_slot(&vt[27], (void*)&HookCommitted);
    patch_slot(&vt[29], (void*)&HookPlaced);
    g_hookCount++;
    {
        SB s; s.n = 0;
        sb_str(&s, "proxy: hooks installed dev="); sb_hex(&s, (u64)device);
        sb_str(&s, " vt="); sb_hex(&s, (u64)vt);
        sb_str(&s, " placed="); sb_hex(&s, (u64)e->placed);
        sb_str(&s, " committed="); sb_hex(&s, (u64)e->committed);
        sb_end(&s);
    }
}

/* ---------------- WARP adapter (optional) ---------------- */

static void* get_warp_adapter(void) {
    WCHAR p[300];
    u32 n = GetSystemDirectoryW(p, 260);
    if (n == 0 || n > 250) return 0;
    const WCHAR* fn = L"\\dxgi.dll";
    u32 i;
    for (i = 0; i <= wlen(fn); i++) p[n + i] = fn[i];
    HANDLE h = LoadLibraryExW(p, (HANDLE)0, 0x800);
    if (!h) return 0;
    typedef i32 (WINAPI *PFN_CF)(const GUID*, void**);
    PFN_CF cf = (PFN_CF)GetProcAddress(h, "CreateDXGIFactory1");
    if (!cf) return 0;
    GUID iid1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
    void* f1 = 0;
    if (cf(&iid1, &f1) < 0 || !f1) return 0;
    void** v1 = *(void***)f1;
    typedef i32 (WINAPI *PFN_QI)(void*, const GUID*, void**);
    PFN_QI qi = (PFN_QI)v1[0];
    GUID iid4 = {0x1bc6ea02, 0xef36, 0x464f, {0xbf, 0x0c, 0x21, 0xba, 0x52, 0x6c, 0xba, 0xfd}};
    void* f4 = 0;
    if (qi(f1, &iid4, &f4) < 0 || !f4) return 0;
    void** v4 = *(void***)f4;
    typedef i32 (WINAPI *PFN_EW)(void*, const GUID*, void**);
    PFN_EW ew = (PFN_EW)v4[28];
    GUID iidA = {0x2411e6fe, 0xf28f, 0x4e80, {0xbc, 0x79, 0x3b, 0xde, 0x70, 0xa7, 0xc6, 0xf5}};
    void* a = 0;
    if (ew(f4, &iidA, &a) < 0) return 0;
    return a;
}

/* ---------------- exports ---------------- */

i32 WINAPI D3D12CreateDevice(void* adapter, u32 minfl, const GUID* riid, void** dev) {
    ensure_real();
    if (!g_realD3D12) return (i32)0x80004005;
    PFN_CREATE_DEVICE f = (PFN_CREATE_DEVICE)GetProcAddress(g_realD3D12, "D3D12CreateDevice");
    if (!f) { log_str("proxy: real D3D12CreateDevice not found"); return (i32)0x80004005; }

    void* useAdapter = adapter;
    int warp = env_is(L"RDR_D3D12_WARP", L'1');
    if (warp) {
        void* wa = get_warp_adapter();
        if (wa) useAdapter = wa;
        log_str(warp && wa ? "proxy: using WARP adapter" : "proxy: WARP adapter unavailable, using default");
    }

    i32 hr = f(useAdapter, minfl, riid, dev);
    {
        SB s; s.n = 0;
        sb_str(&s, "proxy: D3D12CreateDevice adapter="); sb_hex(&s, (u64)adapter);
        sb_str(&s, " fl=0x"); sb_hex(&s, minfl);
        sb_str(&s, " hr=0x"); sb_hex(&s, (u32)hr);
        if (hr >= 0 && dev && *dev) { sb_str(&s, " dev="); sb_hex(&s, (u64)*dev); }
        sb_end(&s);
    }
    if (hr >= 0 && dev && *dev) install_hooks(*dev);
    return hr;
}

u64 WINAPI Ordinal99(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward_ord(99, a, b, c, d, e, f, g, h);
}
u64 WINAPI SetAppCompatStringPointer(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("SetAppCompatStringPointer", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12GetDebugInterface(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12GetDebugInterface", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12CoreCreateLayeredDevice(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12CoreCreateLayeredDevice", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12CoreGetLayeredDeviceSize(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12CoreGetLayeredDeviceSize", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12CoreRegisterLayers(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12CoreRegisterLayers", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12CreateRootSignatureDeserializer(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12CreateRootSignatureDeserializer", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12CreateVersionedRootSignatureDeserializer(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12CreateVersionedRootSignatureDeserializer", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12DeviceRemovedExtendedData(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12DeviceRemovedExtendedData", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12EnableExperimentalFeatures(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12EnableExperimentalFeatures", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12GetInterface(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12GetInterface", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12PIXEventsReplaceBlock(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12PIXEventsReplaceBlock", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12PIXGetThreadInfo(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12PIXGetThreadInfo", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12PIXNotifyWakeFromFenceSignal(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12PIXNotifyWakeFromFenceSignal", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12PIXReportCounter(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12PIXReportCounter", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12SerializeRootSignature(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12SerializeRootSignature", a, b, c, d, e, f, g, h);
}
u64 WINAPI D3D12SerializeVersionedRootSignature(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("D3D12SerializeVersionedRootSignature", a, b, c, d, e, f, g, h);
}
u64 WINAPI GetBehaviorValue(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    return forward("GetBehaviorValue", a, b, c, d, e, f, g, h);
}

BOOL WINAPI DllMain(HANDLE h, u32 reason, void* res) {
    (void)h; (void)reason; (void)res;
    return TRUE;
}

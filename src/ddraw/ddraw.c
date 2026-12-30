/*
 * Replacement ddraw.dll for "Invasion au pays de Kellogg's" (Tony2.exe, 1999).
 *
 * The game wants a 640x400 16-bit display mode, which Windows 10/11 only emulates
 * (and whose colors break after Alt+Tab). Placed next to Tony2.exe, this DLL keeps the
 * desktop resolution and shows the scaled-up game image in an ordinary full-screen window.
 *
 *  - The screen (primary surface + back buffer) is handled entirely here.
 *  - Everything else is forwarded to the real Windows DirectDraw, which DirectShow
 *    needs to decode the MPEG videos.
 *
 * No dependencies: neither the Windows SDK nor a C library. See build.ps1.
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef int            i32;
typedef long long      i64;
typedef void          *H;
typedef struct { i32 left, top, right, bottom; } RECT;
typedef struct { u32 size; RECT monitor, work; u32 flags; char name[32]; } MONITORINFO; /* MONITORINFOEXA */

#define API __declspec(dllimport)
#define STD __stdcall

/* kernel32 */
API H    STD LoadLibraryA(const char *);
API void*STD GetProcAddress(H, const char *);
API H    STD GetModuleHandleA(const char *);
API u32  STD GetSystemDirectoryA(char *, u32);
API i32  STD QueryPerformanceCounter(i64 *);
API i32  STD QueryPerformanceFrequency(i64 *);
API void STD Sleep(u32);
API H    STD CreateThread(void *, u32, u32 (STD *)(void *), void *, u32, u32 *);
API i32  STD SetThreadPriority(H, i32);
API void STD InitializeCriticalSection(void *);
API void STD EnterCriticalSection(void *);
API void STD LeaveCriticalSection(void *);
/* winmm */
API u32  STD timeBeginPeriod(u32);
/* user32 */
API H    STD GetDC(H);
API i32  STD ReleaseDC(H, H);
API i32  STD GetClientRect(H, RECT *);
API i32  STD SetWindowPos(H, H, i32, i32, i32, i32, u32);
API H    STD MonitorFromWindow(H, u32);
API i32  STD GetMonitorInfoA(H, MONITORINFO *);
API i32  STD SetProcessDPIAware(void);
API i32  STD EnumDisplayMonitors(H, const RECT *, i32 (STD *)(H, H, RECT *, i32), i32);
API u16  STD GetAsyncKeyState(i32);
API H    STD GetForegroundWindow(void);
/* advapi32 */
API i32  STD RegGetValueA(H, const char *, const char *, u32, u32 *, void *, u32 *);
API i32  STD RegSetKeyValueA(H, const char *, const char *, u32, const void *, u32);
/* gdi32 */
API H    STD CreateCompatibleDC(H);
API H    STD CreateDIBSection(H, const void *, u32, void **, H, u32);
API H    STD SelectObject(H, H);
API i32  STD GdiFlush(void);
API i32  STD SetStretchBltMode(H, i32);
API i32  STD SetBrushOrgEx(H, i32, i32, void *);
API i32  STD PatBlt(H, i32, i32, i32, i32, u32);
API i32  STD BitBlt(H, i32, i32, i32, i32, H, i32, i32, u32);
API i32  STD StretchBlt(H, i32, i32, i32, i32, H, i32, i32, i32, i32, u32);
API i32  STD StretchDIBits(H, i32, i32, i32, i32, i32, i32, i32, i32, const void *, const void *, u32, u32);

#define SRCCOPY        0x00CC0020
#define BLACKNESS      0x00000042
#define COLORONCOLOR   3
#define HALFTONE       4
#define DD_OK          0
#define E_NOINTERFACE  0x80004002u
#define DDERR_UNSUPPORTED   0x80004001u
#define DDERR_INVALIDPARAMS 0x80070057u
#define DDSCAPS_BACKBUFFER     0x00000004
#define DDSCAPS_PRIMARYSURFACE 0x00000200
#define DDSCL_NORMAL           8

typedef struct { u32 size, flags, fourcc, bits, r, g, b, a; } PIXFMT;
typedef struct {
    u32 size, flags, height, width; i32 pitch; u32 backbuffers, mips, alphabits, reserved;
    void *surface; u32 colorkeys[8]; PIXFMT fmt; u32 caps;
} DDSD;                                             /* DDSURFACEDESC, 108 bytes */
_Static_assert(sizeof(DDSD) == 108, "DDSURFACEDESC");

/* Required by the compiler when there is no C library. */
int _fltused = 0;
#pragma function(memset, memcpy)
void *memset(void *d, int c, u32 n) { volatile u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, u32 n) { volatile u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }

/* -------------------------------------------------------------------- Display */

#define MAX_W 640
#define MAX_H 480

static H   g_window;
static u32 g_width = 640, g_height = 400;
/* Room after the image: the original game overruns it by 40 lines in some cases. */
static u16 g_pixels[2][MAX_W * (MAX_H + 64)];
static u32 g_front;                                 /* index of the displayed buffer */

/* Largest num:den rectangle that fits, centered in the window. */
static RECT fit(const RECT *c, i32 num, i32 den)
{
    RECT r;
    i32 w = c->right, h = w * den / num;
    if (h > c->bottom) { h = c->bottom; w = h * num / den; }
    r.left = (c->right - w) / 2;  r.right  = r.left + w;
    r.top  = (c->bottom - h) / 2; r.bottom = r.top + h;
    return r;
}

/* Black bars around the image (GDI path). */
static void bars(H dc, const RECT *c, const RECT *r)
{
    PatBlt(dc, 0, 0, r->left, c->bottom, BLACKNESS);
    PatBlt(dc, r->right, 0, c->right - r->right, c->bottom, BLACKNESS);
    PatBlt(dc, 0, 0, c->right, r->top, BLACKNESS);
    PatBlt(dc, 0, r->bottom, c->right, c->bottom - r->bottom, BLACKNESS);
}

/* ------------------------------------------------------------ Choice of screen */

/* F11 moves the game to the next screen. The choice is kept with the game's settings. */
#define VK_F11  0x7A
#define HKCU    ((H)0x80000001)
#define REG_KEY "Software\\Kellogg\\NewAdventures"
#define REG_VAL "Screen"

static H   g_monitors[16];
static u32 g_monitor_count;

static i32 STD add_monitor(H monitor, H dc, RECT *r, i32 param)
{
    (void)dc; (void)r; (void)param;
    if (g_monitor_count < 16) g_monitors[g_monitor_count++] = monitor;
    return 1;
}

static void list_monitors(void)
{
    g_monitor_count = 0;
    EnumDisplayMonitors(0, 0, add_monitor, 0);
}

static int monitor_info(H monitor, MONITORINFO *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->size = sizeof *mi;
    return GetMonitorInfoA(monitor, mi);
}

static volatile u32 g_pause, g_displaying;            /* asks the display thread to stop; it is running */

/* Full screen but not "always on top", so Alt+Tab works normally. */
static void fill_monitor(H monitor)
{
    MONITORINFO mi;
    u32 i;
    if (!g_window || !monitor_info(monitor, &mi)) return;
    /* Stop the display thread first: the driver can freeze for seconds if the window leaves
     * the screen while an image is being shown there. */
    g_pause = 1;
    for (i = 0; i < 300 && g_displaying; i++) Sleep(1);
    SetWindowPos(g_window, (H)-2, mi.monitor.left, mi.monitor.top,
                 mi.monitor.right - mi.monitor.left, mi.monitor.bottom - mi.monitor.top, 0x40);
    g_pause = 0;
}

/* The screen saved last time if it is connected, otherwise the one the window is on. */
static H saved_monitor(void)
{
    MONITORINFO mi;
    char name[32];
    u32 size = sizeof name, i, k;
    if (RegGetValueA(HKCU, REG_KEY, REG_VAL, 2 /* REG_SZ */, 0, name, &size) == 0) {
        list_monitors();
        for (i = 0; i < g_monitor_count; i++) {
            if (!monitor_info(g_monitors[i], &mi)) continue;
            for (k = 0; k < 31 && name[k] && name[k] == mi.name[k]; k++) ;
            if (name[k] == mi.name[k]) return g_monitors[i];
        }
    }
    return MonitorFromWindow(g_window, 1);
}

static void check_screen_key(void)
{
    static int was_down;
    int down = (GetAsyncKeyState(VK_F11) & 0x8000) && GetForegroundWindow() == g_window;
    if (down && !was_down) {
        H current = MonitorFromWindow(g_window, 2);
        MONITORINFO mi;
        u32 i, n = 0;
        list_monitors();
        for (i = 0; i < g_monitor_count; i++) if (g_monitors[i] == current) n = i + 1;
        if (g_monitor_count > 1 && monitor_info(g_monitors[n % g_monitor_count], &mi)) {
            fill_monitor(g_monitors[n % g_monitor_count]);
            for (i = 0; i < 31 && mi.name[i]; i++) ;
            RegSetKeyValueA(HKCU, REG_KEY, REG_VAL, 1 /* REG_SZ */, mi.name, i + 1);
        }
    }
    was_down = down;
}

/* Scaling on the graphics card (Direct3D 9). The image is first doubled as is, then
 * stretched with filtering: sharp, without unevenly sized pixels. */
typedef struct {
    u32 width, height, format, count, multisample, quality, swap; H window;
    u32 windowed, depth, depth_format, flags, refresh, interval;
} D3DPARAMS;
#define ZOOM 2
#define CALL(obj, index, type) ((type)(*(void ***)(obj))[index])
typedef u32 (STD *ComFn)(void *);

static void *g_d3d, *g_device, *g_target;            /* target = buffer shown by Direct3D */
static void *g_image, *g_video;                      /* game image, video image */
static i32   g_dev_w, g_dev_h;
static H     g_dev_monitor;
static int   g_new_device;                           /* its surfaces are still empty */
static u32   g_failures;                             /* after 3 failed creations: GDI */

static void d3d_close(void)
{
    if (g_video)  CALL(g_video, 2, ComFn)(g_video);
    if (g_image)  CALL(g_image, 2, ComFn)(g_image);
    if (g_target) CALL(g_target, 2, ComFn)(g_target);
    if (g_device) CALL(g_device, 2, ComFn)(g_device);
    g_video = g_image = g_target = g_device = 0;
}

/* Creates an image that can be rewritten while the card still uses its previous content. */
static void *d3d_image(u32 w, u32 h, u32 format)
{
    typedef u32 (STD *CreateTexture)(void *, u32, u32, u32, u32, u32, u32, void **, H);
    typedef u32 (STD *GetLevel)(void *, u32, void **);
    void *texture, *surface;
    if (CALL(g_device, 23, CreateTexture)(g_device, w, h, 1, 0x200 /* dynamic */, format, 0, &texture, 0) != DD_OK) return 0;
    if (CALL(texture, 18, GetLevel)(texture, 0, &surface) != DD_OK) surface = 0;
    CALL(texture, 2, ComFn)(texture);               /* the surface keeps it alive */
    return surface;
}

static int d3d_open(i32 w, i32 h)
{
    typedef void *(STD *Create9)(u32);
    typedef H (STD *GetAdapterMonitor)(void *, u32);
    typedef u32 (STD *CreateDevice)(void *, u32, u32, H, u32, D3DPARAMS *, void **);
    typedef u32 (STD *GetBackBuffer)(void *, u32, u32, u32, void **);
    D3DPARAMS p;
    H monitor = MonitorFromWindow(g_window, 2);
    u32 i, adapter = 0;
    if (g_device && w == g_dev_w && h == g_dev_h && monitor == g_dev_monitor) return 1;
    d3d_close();
    if (g_failures >= 3) return 0;
    if (!g_d3d) {
        H lib = LoadLibraryA("d3d9.dll");
        Create9 create = lib ? (Create9)GetProcAddress(lib, "Direct3DCreate9") : 0;
        if (!create || !(g_d3d = create(32))) { g_failures = 3; return 0; }
    }
    /* Use the graphics card that drives the current screen */
    for (i = CALL(g_d3d, 4, ComFn)(g_d3d); i-- > 0; )
        if (CALL(g_d3d, 15, GetAdapterMonitor)(g_d3d, i) == monitor) adapter = i;
    memset(&p, 0, sizeof p);
    p.width = (u32)w; p.height = (u32)h; p.format = 22 /* X8R8G8B8 */; p.count = 1;
    p.swap = 1 /* DISCARD */; p.window = g_window; p.windowed = 1; p.interval = 0x80000000; /* immediate */
    /* 0x40: hardware processing; 0x02: keep the FPU precision, which the game relies on */
    if (CALL(g_d3d, 16, CreateDevice)(g_d3d, adapter, 1, g_window, 0x42, &p, &g_device) != DD_OK) {
        g_device = 0; g_failures++; return 0;
    }
    if (CALL(g_device, 18, GetBackBuffer)(g_device, 0, 0, 0, &g_target) != DD_OK ||
        !(g_image = d3d_image(MAX_W * ZOOM, MAX_H * ZOOM, 23 /* R5G6B5 */)) ||
        !(g_video = d3d_image(MAX_W, MAX_H, 22 /* X8R8G8B8 */))) {
        d3d_close(); g_failures++; return 0;
    }
    g_dev_w = w; g_dev_h = h; g_dev_monitor = monitor; g_new_device = 1;
    return 1;
}

/* Stretches a surface to the window, with black bars around it. */
static void d3d_show(void *surface, const RECT *src, const RECT *dst)
{
    typedef u32 (STD *ColorFill)(void *, void *, const RECT *, u32);
    typedef u32 (STD *Stretch)(void *, void *, const RECT *, void *, const RECT *, u32);
    typedef u32 (STD *Present)(void *, const RECT *, const RECT *, H, void *);
    CALL(g_device, 35, ColorFill)(g_device, g_target, 0, 0);
    if (CALL(g_device, 34, Stretch)(g_device, surface, src, g_target, dst, 2 /* linear */) != DD_OK ||
        CALL(g_device, 17, Present)(g_device, 0, 0, 0, 0) != DD_OK)
        d3d_close();                                /* driver restart, sleep...: recreated later */
}

/* What the game wants on screen. The game's thread changes it, the display thread shows it. */
enum { SHOW_NOTHING, SHOW_GAME, SHOW_VIDEO };
static u32   g_lock[6];                              /* CRITICAL_SECTION */
static volatile u32 g_show, g_serial;                /* kind of image, number of the latest one */
static volatile u32 g_shown, g_shown_kind;           /* image on the card: number, kind */
static H     g_video_dc;                             /* latest video frame, 32-bit */
static u32  *g_video_bits;
static RECT  g_video_size;

typedef struct { u32 size; i32 w, h; u16 planes, bits; u32 comp, image, x, y, used, important, mask[3]; } BITMAP_INFO;

static void bitmap_info(BITMAP_INFO *bmi, i32 h, u16 bits)
{
    memset(bmi, 0, sizeof *bmi);
    bmi->size = 40; bmi->w = MAX_W; bmi->h = -h; bmi->planes = 1; bmi->bits = bits;
    if (bits == 16) {
        bmi->comp = 3; /* BI_BITFIELDS */
        bmi->mask[0] = 0xF800; bmi->mask[1] = 0x07E0; bmi->mask[2] = 0x001F;
    }
}

/* Copies the latest image to the graphics card. Returns 0 if there is nothing to show.
 * The driver is never called with g_lock held: if it stalls, the game must not. */
static int d3d_upload(u32 kind)
{
    typedef u32 (STD *LockRect)(void *, void *, const RECT *, u32);
    struct { i32 pitch; u8 *bits; } lock;
    void *surface = kind == SHOW_VIDEO ? g_video : g_image;
    int done = 0;
    u32 x, y;
    /* DISCARD: get fresh memory instead of waiting for the card to finish with the old image.
     * That wait can last forever (AMD driver, when Windows changes the way it shows the window). */
    if (CALL(surface, 13, LockRect)(surface, &lock, 0, 0x2000) != DD_OK) { d3d_close(); return 0; }
    EnterCriticalSection(g_lock);
    if (g_show != kind) ;                           /* just changed: next time */
    else if (kind == SHOW_VIDEO) {
        for (y = 0; y < (u32)g_video_size.bottom; y++) {
            u32 *a = (u32 *)(lock.bits + (i32)y * lock.pitch);
            const u32 *in = g_video_bits + y * MAX_W;
            for (x = 0; x < (u32)g_video_size.right; x++) a[x] = in[x];
        }
        done = 1;
    } else {
        const u16 *in = g_pixels[g_front];
        for (y = 0; y < g_height; y++, in += MAX_W) {
            u32 *a = (u32 *)(lock.bits + (i32)(y * ZOOM) * lock.pitch);
            u32 *b = (u32 *)((u8 *)a + lock.pitch);
            for (x = 0; x < g_width; x++) a[x] = b[x] = in[x] * 0x10001u;
        }
        done = 1;
    }
    if (done) g_shown = g_serial;
    LeaveCriticalSection(g_lock);
    CALL(surface, 14, ComFn)(surface);
    return done;
}

/* Fallback without Direct3D */
static void gdi_show(const RECT *c, const RECT *r)
{
    BITMAP_INFO bmi;
    H dc = GetDC(g_window);
    if (!dc) return;
    bars(dc, c, r);
    if (g_show == SHOW_VIDEO) {
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, 0);
        StretchBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top,
                   g_video_dc, 0, 0, g_video_size.right, g_video_size.bottom, SRCCOPY);
    } else {
        bitmap_info(&bmi, (i32)g_height, 16);
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, r->left, r->top, r->right - r->left, r->bottom - r->top,
                      0, 0, (i32)g_width, (i32)g_height, g_pixels[g_front], &bmi, 0, SRCCOPY);
    }
    ReleaseDC(g_window, dc);
}

/* Shows each new image, and shows it again until the next one, about 144 times per second in
 * all. The game only makes 36 images per second: a FreeSync or G-Sync screen would slow down to
 * that pace, which is below the range many of them handle. Windows also skips some images on a
 * second screen: the next repeat makes up for it before it can be seen. */
static u32 STD display_thread(void *param)
{
    i64 freq, now, arrival = 0, next = 0, step = 0;
    u32 seen = 0, count = 0, repeats = 0;
    (void)param;
    QueryPerformanceFrequency(&freq);
    for (;; Sleep(1)) {
        RECT c, r, src = { 0, 0, 0, 0 };
        u32 kind = g_show;
        if (g_pause) { d3d_close(); g_displaying = 0; continue; }
        g_displaying = 1;
        if (g_pause || !kind || !g_window || !GetClientRect(g_window, &c) || c.right <= 0 || c.bottom <= 0) continue;

        QueryPerformanceCounter(&now);
        if (seen != g_serial) {
            /* Spread the repeats evenly over the time between two images */
            i64 gap = now - arrival;
            if (gap > (i64)((double)freq * 0.1)) gap = (i64)((double)freq * 0.1);
            count = (u32)((double)gap * 144.0 / (double)freq + 0.5);
            if (!count) count = 1;
            step = (i64)((double)gap / (double)count);
            seen = g_serial; arrival = now; repeats = 0;
        } else if (now < next && !g_new_device) continue;
        else repeats++;
        /* The next image is due after the last repeat: leave it some time to arrive */
        next = now + step + (repeats + 1 == count ? (i64)((double)freq * 0.002) : 0);

        if (kind == SHOW_VIDEO) { r = fit(&c, 4, 3); src = g_video_size; }
        else {
            r = fit(&c, (i32)g_width, (i32)g_height);
            src.right = (i32)g_width * ZOOM; src.bottom = (i32)g_height * ZOOM;
        }
        if (d3d_open(c.right, c.bottom)) {
            if (g_new_device || kind != g_shown_kind || g_shown != g_serial) {
                if (!d3d_upload(kind)) { next = now; continue; }
                g_new_device = 0; g_shown_kind = kind;
            }
            d3d_show(kind == SHOW_VIDEO ? g_video : g_image, &src, &r);
        } else if (g_shown != g_serial) {
            EnterCriticalSection(g_lock);
            gdi_show(&c, &r);
            g_shown = g_serial;
            LeaveCriticalSection(g_lock);
        }
    }
}

static void start_display(void)
{
    static H thread;
    BITMAP_INFO bmi;
    H bitmap;
    if (thread) return;
    timeBeginPeriod(1);                             /* otherwise Sleep(1) lasts 16 ms */
    InitializeCriticalSection(g_lock);
    bitmap_info(&bmi, MAX_H, 32);
    g_video_dc = CreateCompatibleDC(0);
    bitmap = CreateDIBSection(g_video_dc, &bmi, 0, (void **)&g_video_bits, 0, 0);
    SelectObject(g_video_dc, bitmap);
    thread = CreateThread(0, 0, display_thread, 0, 0, 0);
    SetThreadPriority(thread, 1);
}

/* Announces a new image to the display thread. */
static void present(void)
{
    EnterCriticalSection(g_lock);
    g_show = SHOW_GAME;
    g_serial++;
    LeaveCriticalSection(g_lock);
}

/* The real Flip waited for the vertical blank (60 Hz): keep that pace. */
static void wait_frame(void)
{
    static i64 freq, next;
    i64 now, frame;
    if (!freq) QueryPerformanceFrequency(&freq);
    frame = (i64)((double)freq / 60.0);
    QueryPerformanceCounter(&now);
    if (now - next > frame || next - now > frame) next = now;   /* first call, or running late */
    while (now < next) {
        if ((double)(next - now) / (double)freq > 0.002) Sleep(1);
        QueryPerformanceCounter(&now);
    }
    next += frame;
}

/* ----------------------------------------------------------- Screen surfaces */

typedef struct { void **vtbl; u32 back; } Surface;  /* back: 0 = primary, 1 = back buffer */
static void *surface_vtbl[36];
static Surface g_primary = { surface_vtbl, 0 }, g_back = { surface_vtbl, 1 };

static u16 *pixels_of(Surface *s) { return g_pixels[g_front ^ s->back]; }

static void describe(Surface *s, DDSD *d)
{
    memset(d, 0, sizeof *d);
    d->size = sizeof *d;
    d->flags = 0x100F;                              /* CAPS|HEIGHT|WIDTH|PITCH|PIXELFORMAT */
    d->width = g_width; d->height = g_height; d->pitch = MAX_W * 2;
    d->fmt.size = sizeof d->fmt; d->fmt.flags = 0x40; d->fmt.bits = 16;
    d->fmt.r = 0xF800; d->fmt.g = 0x07E0; d->fmt.b = 0x001F;
    d->caps = s->back ? DDSCAPS_BACKBUFFER : DDSCAPS_PRIMARYSURFACE;
}

static u32 STD s_QueryInterface(Surface *s, void *iid, void **out) { (void)s; (void)iid; *out = 0; return E_NOINTERFACE; }
static u32 STD s_ref(Surface *s) { (void)s; return 1; }   /* static objects */
static u32 STD s_ok1(Surface *s) { (void)s; return DD_OK; }

static u32 STD s_no2(Surface *s, u32 a) { (void)s; (void)a; return DDERR_UNSUPPORTED; }
static u32 STD s_no3(Surface *s, u32 a, u32 b) { (void)s; (void)a; (void)b; return DDERR_UNSUPPORTED; }
static u32 STD s_no4(Surface *s, u32 a, u32 b, u32 c) { (void)s; (void)a; (void)b; (void)c; return DDERR_UNSUPPORTED; }
static u32 STD s_no6(Surface *s, u32 a, u32 b, u32 c, u32 d, u32 e) { (void)s; (void)a; (void)b; (void)c; (void)d; (void)e; return DDERR_UNSUPPORTED; }

/* The game's only use: copying a video frame (a real surface) to the whole screen. */
static u32 STD s_Blt(Surface *s, RECT *dst, void **src, RECT *sr, u32 flags, void *fx)
{
    typedef u32 (STD *GetDCFn)(void *, H *);
    typedef u32 (STD *ReleaseDCFn)(void *, H);
    void **v;
    H sdc;
    u32 hr;
    (void)s; (void)dst; (void)flags; (void)fx;
    if (!src || !sr) return DDERR_UNSUPPORTED;
    check_screen_key();
    v = *(void ***)src;
    if ((hr = ((GetDCFn)v[17])(src, &sdc)) != DD_OK) return hr;
    EnterCriticalSection(g_lock);
    g_video_size.right = sr->right - sr->left < MAX_W ? sr->right - sr->left : MAX_W;
    g_video_size.bottom = sr->bottom - sr->top < MAX_H ? sr->bottom - sr->top : MAX_H;
    BitBlt(g_video_dc, 0, 0, g_video_size.right, g_video_size.bottom, sdc, sr->left, sr->top, SRCCOPY);
    GdiFlush();
    g_show = SHOW_VIDEO;
    g_serial++;
    LeaveCriticalSection(g_lock);
    ((ReleaseDCFn)v[26])(src, sdc);
    return DD_OK;
}

static u32 STD s_Flip(Surface *s, void *target, u32 flags)
{
    (void)s; (void)target; (void)flags;
    wait_frame();
    check_screen_key();
    EnterCriticalSection(g_lock);                   /* not while the old image is being copied */
    g_front ^= 1;
    g_show = SHOW_GAME;
    g_serial++;
    LeaveCriticalSection(g_lock);
    return DD_OK;
}

static u32 STD s_GetAttachedSurface(Surface *s, u32 *caps, Surface **out) { (void)s; (void)caps; *out = &g_back; return DD_OK; }
static u32 STD s_GetCaps(Surface *s, u32 *caps) { *caps = s->back ? DDSCAPS_BACKBUFFER : DDSCAPS_PRIMARYSURFACE; return DD_OK; }
static u32 STD s_GetPixelFormat(Surface *s, PIXFMT *f) { DDSD d; describe(s, &d); *f = d.fmt; return DD_OK; }
static u32 STD s_GetSurfaceDesc(Surface *s, DDSD *d) { describe(s, d); return DD_OK; }

static u32 STD s_Lock(Surface *s, RECT *r, DDSD *d, u32 flags, H event)
{
    (void)flags; (void)event;
    if (!d) return DDERR_INVALIDPARAMS;
    describe(s, d);
    d->flags |= 0x800;                              /* DDSD_LPSURFACE */
    d->surface = pixels_of(s) + (r ? r->top * MAX_W + r->left : 0);
    return DD_OK;
}

static u32 STD s_Unlock(Surface *s, void *p) { (void)p; if (!s->back) present(); return DD_OK; }

static void *surface_vtbl[36] = {
    s_QueryInterface, s_ref, s_ref,
    s_no2, s_no2, s_Blt, s_no4, s_no6, s_no3, s_no3, s_no4, /* AddAttached .. EnumOverlayZOrders */
    s_Flip, s_GetAttachedSurface, s_no2, s_GetCaps, s_no2, s_no3, /* .. GetColorKey */
    s_no2, s_no2, s_no3, s_no2, s_GetPixelFormat, s_GetSurfaceDesc, s_no3, /* GetDC .. Initialize */
    s_ok1, s_Lock, s_no2, s_ok1, s_no2, s_no3, s_no3, s_no2, /* IsLost .. SetPalette */
    s_Unlock, s_no6, s_no2, s_no3
};

/* ---------------------------------------------------- IDirectDraw and IDirectDraw2 */

typedef struct { void **vtbl; void **real; } Draw;
static void *draw1_vtbl[23], *draw2_vtbl[24];
static Draw g_draw1 = { draw1_vtbl, 0 }, g_draw2 = { draw2_vtbl, 0 };

typedef struct { u32 a, b, c, d; } IID;
static int same(const IID *x, const IID *y) { return x->a == y->a && x->b == y->b && x->c == y->c && x->d == y->d; }
static const IID IID_Unknown = { 0x00000000, 0x00000000, 0x000000C0, 0x46000000 };
static const IID IID_Draw1   = { 0x6C14DB80, 0x11CEA733, 0x200021A5, 0x60E50BAF };
static const IID IID_Draw2   = { 0xB3A6F3E0, 0x11CF2B43, 0xAA00DEA2, 0x5633B900 };

#define REAL(self, index, type) ((type)(*(void ***)(self)->real)[index])
typedef u32 (STD *QIFn)(void *, const IID *, void **);
typedef u32 (STD *RefFn)(void *);
typedef u32 (STD *CoopFn)(void *, H, u32);
typedef u32 (STD *CreateFn)(void *, DDSD *, void **, void *);

static u32 STD d_QueryInterface(Draw *s, const IID *iid, void **out)
{
    u32 hr = REAL(s, 0, QIFn)(s->real, iid, out);
    if (hr != DD_OK) return hr;
    if (same(iid, &IID_Draw2))                                  { g_draw2.real = *out; *out = &g_draw2; }
    else if (same(iid, &IID_Draw1) || same(iid, &IID_Unknown))  { g_draw1.real = *out; *out = &g_draw1; }
    return DD_OK;
}

static u32 STD d_CreateSurface(Draw *s, DDSD *d, void **out, void *outer)
{
    if (d && (d->flags & 1) && (d->caps & DDSCAPS_PRIMARYSURFACE)) { *out = &g_primary; return DD_OK; }
    return REAL(s, 6, CreateFn)(s->real, d, out, outer);
}

static u32 STD d_SetCooperativeLevel(Draw *s, H window, u32 flags)
{
    (void)flags;
    g_window = window;
    return REAL(s, 20, CoopFn)(s->real, window, DDSCL_NORMAL);
}

static u32 set_mode(u32 w, u32 h, u32 bits)
{
    static int placed;
    if (w != MAX_W || h > MAX_H || bits != 16) return DDERR_UNSUPPORTED;
    start_display();
    EnterCriticalSection(g_lock);
    g_width = w; g_height = h;
    LeaveCriticalSection(g_lock);
    fill_monitor(placed ? MonitorFromWindow(g_window, 1) : saved_monitor());
    placed = 1;
    return DD_OK;
}
static u32 STD d1_SetDisplayMode(Draw *s, u32 w, u32 h, u32 b) { (void)s; return set_mode(w, h, b); }
static u32 STD d2_SetDisplayMode(Draw *s, u32 w, u32 h, u32 b, u32 hz, u32 f) { (void)s; (void)hz; (void)f; return set_mode(w, h, b); }
static u32 STD d_RestoreDisplayMode(Draw *s) { (void)s; return DD_OK; }

/* Forwards the call unchanged to the real DirectDraw: swaps "this", then jumps to the method. */
#define FORWARD(n) static __declspec(naked) void f##n(void) { \
    __asm mov eax, [esp + 4] __asm mov eax, [eax + 4] __asm mov [esp + 4], eax \
    __asm mov ecx, [eax] __asm jmp dword ptr [ecx + n * 4] }
FORWARD(1) FORWARD(2) FORWARD(3) FORWARD(4) FORWARD(5) FORWARD(7) FORWARD(8) FORWARD(9) FORWARD(10)
FORWARD(11) FORWARD(12) FORWARD(13) FORWARD(14) FORWARD(15) FORWARD(16) FORWARD(17) FORWARD(18)
FORWARD(22) FORWARD(23)

#define COMMON d_QueryInterface, f1, f2, f3, f4, f5, d_CreateSurface, f7, f8, f9, f10, f11, f12, \
               f13, f14, f15, f16, f17, f18, d_RestoreDisplayMode, d_SetCooperativeLevel
static void *draw1_vtbl[23] = { COMMON, d1_SetDisplayMode, f22 };
static void *draw2_vtbl[24] = { COMMON, d2_SetDisplayMode, f22, f23 };

/* ------------------------------------------------------------ Exported functions */

/* All 22 exports of the real DLL are provided: Windows components loaded into the game, such
 * as d3dim.dll, import its internal functions and fail to load if one is missing. */
#define EXPORTS 22
static void *g_real[EXPORTS];
static const char *const g_names[EXPORTS] = {
    "DirectDrawCreate", "DirectDrawCreateEx", "DirectDrawCreateClipper", "DirectDrawEnumerateA",
    "DirectDrawEnumerateW", "DirectDrawEnumerateExA", "DirectDrawEnumerateExW", "DllGetClassObject",
    "AcquireDDThreadLock", "ReleaseDDThreadLock", "CompleteCreateSysmemSurface",
    "D3DParseUnknownCommand", "DDGetAttachedSurfaceLcl", "DDInternalLock",
    "DDInternalUnlock", "DSoundHelp", "DllCanUnloadNow",
    "GetDDSurfaceLocal", "GetOLEThunkData", "GetSurfaceFromDC",
    "RegisterSpecialCase", "SetAppCompatData"
};

static int load_real(void)
{
    char path[300];
    u32 n, i;
    H lib;
    if (g_real[0]) return 1;
    n = GetSystemDirectoryA(path, 260);
    for (i = 0; i < 11; i++) path[n + i] = "\\ddraw.dll"[i];
    if (!(lib = LoadLibraryA(path))) return 0;
    for (i = 0; i < EXPORTS; i++) g_real[i] = GetProcAddress(lib, g_names[i]);
    return g_real[0] != 0;
}

/* The game calls DirectDrawCreate only once, at startup, and is the only one to get our
 * objects. Later calls come from DirectShow. (The caller's address is not reliable: Windows
 * compatibility fixes sometimes sit in between.) */
u32 STD My_DirectDrawCreate(void *guid, void **out, void *outer)
{
    u32 hr;
    if (!load_real()) return DDERR_UNSUPPORTED;
    hr = ((u32 (STD *)(void *, void **, void *))g_real[0])(guid, out, outer);
    if (hr == DD_OK && !g_draw1.real) { g_draw1.real = *out; *out = &g_draw1; }
    return hr;
}

#define EXPORT_FORWARD(name, i) __declspec(naked) void name(void) { \
    __asm call load_real __asm jmp dword ptr [g_real + i * 4] }
EXPORT_FORWARD(My_CreateEx, 1)
EXPORT_FORWARD(My_CreateClipper, 2)
EXPORT_FORWARD(My_EnumerateA, 3)
EXPORT_FORWARD(My_EnumerateW, 4)
EXPORT_FORWARD(My_EnumerateExA, 5)
EXPORT_FORWARD(My_EnumerateExW, 6)
EXPORT_FORWARD(My_DllGetClassObject, 7)
EXPORT_FORWARD(My_AcquireDDThreadLock, 8)
EXPORT_FORWARD(My_ReleaseDDThreadLock, 9)
EXPORT_FORWARD(My_CompleteCreateSysmemSurface, 10)
EXPORT_FORWARD(My_D3DParseUnknownCommand, 11)
EXPORT_FORWARD(My_DDGetAttachedSurfaceLcl, 12)
EXPORT_FORWARD(My_DDInternalLock, 13)
EXPORT_FORWARD(My_DDInternalUnlock, 14)
EXPORT_FORWARD(My_DSoundHelp, 15)
EXPORT_FORWARD(My_DllCanUnloadNow, 16)
EXPORT_FORWARD(My_GetDDSurfaceLocal, 17)
EXPORT_FORWARD(My_GetOLEThunkData, 18)
EXPORT_FORWARD(My_GetSurfaceFromDC, 19)
EXPORT_FORWARD(My_RegisterSpecialCase, 20)
EXPORT_FORWARD(My_SetAppCompatData, 21)

i32 STD DllMain(H instance, u32 reason, void *reserved)
{
    (void)instance; (void)reserved;
    if (reason == 1) {                              /* real pixels, even with Windows scaling */
        typedef i32 (STD *SetContext)(H);
        SetContext set = (SetContext)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
        if (!set || !set((H)-4 /* per monitor, v2 */)) SetProcessDPIAware();
    }
    return 1;
}

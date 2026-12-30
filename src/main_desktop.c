/*
SQLon - main_desktop.c
The interactive build: an RGFW window, the fixed-step frame loop, and the
translation of window-system events into the input calls of ui.h. Nothing in
here draws anything itself - the exact same ui.h code path is exercised by
main_headless.c, which is what keeps the screenshot tests meaningful.

Exit codes: 0 clean | 1 window/context | 2 GL load | 3 renderer/fonts
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
/* getrusage: the process's own user and system CPU time, for the F6 overlay's
   CPU percentage. Windows takes the same two numbers from GetProcessTimes. */
#include <sys/resource.h>
#endif

#if defined(_WIN32) && !defined(SQLO_GPU_D3D11)
#define RGFW_OPENGL
#elif defined(_WIN32)
/* The D3D11 build asks RGFW for nothing: a plain Win32 window, and the GPU
   backend (ng_gpu_be_dx11.h) creates the device and the swapchain itself. */
#elif defined(__APPLE__)
/* macOS: RGFW picks its Cocoa backend by itself (__APPLE__ without RGFW_X11,
   RGFW.h:210), and RGFW_OPENGL turns the native GL surface on: RGFW_loadGL
   loads the com.apple.opengl bundle at run time, and the whole _OpenGL API
   surface - RGFW_initOpenGL, RGFW_windowOpenGL, makeCurrentContext /
   swapBuffers / swapInterval_OpenGL, RGFW_getProcAddress_OpenGL - is plain
   C. No EGL here: Apple's EGL has no on-screen window-surface support, so
   the EGL/X11 path below stays Linux's. */
#define RGFW_OPENGL
#else
#define RGFW_EGL
#include <EGL/egl.h>
#endif
/* Keep the window live while a person drags its corner. Both halves of that
   sentence are platform-specific, and neither is this program's bug to fix:
   Windows runs a drag-resize inside DefWindowProc's own modal loop, which does
   not return to the frame loop until the button comes up; the picture for the
   whole drag is the last one drawn, stretched by the compositor. The define
   makes RGFW put a timer up for the drag (WM_ENTERSIZEMOVE / WM_EXITSIZEMOVE),
   which is what keeps messages - and so refreshes - arriving. On X11 the window
   manager decides: one that composites will scale the old contents unless the
   client says it can keep up, by advertising _NET_WM_SYNC_REQUEST and a counter
   the compositor waits on after each intermediate size; without it the drag
   shows a stretched picture no matter how ready this program is to draw - it
   never gets asked. What this program does with the chance is follow_window,
   below: the layout is recomputed at the new size, not stretched to it. */
#define RGFW_ADVANCED_SMOOTH_RESIZE
#define RGFW_IMPLEMENTATION
#include "RGFW.h"

#ifdef _WIN32
/* The taskbar identity call - SetCurrentProcessExplicitAppUserModelID - is
   declared in shobjidl.h, which windows.h does not pull in. shell32.dll
   carries it, and the Windows link already names -lshell32. */
#include <shobjidl.h>
/* The custom frame's DWM edge - DwmExtendFrameIntoClientArea, the one pixel of
   the shell's frame extended into the client's top that keeps the Win11 rounding
   and the snap offers - is declared in dwmapi.h, carried by dwmapi.dll, which
   the Windows link names. */
#include <dwmapi.h>
#endif

/* The engine (GL loader, GPU, text, resources, inflate) is not compiled
   into this TU: it is libengine.a, one translation unit (libs/engine/engine.c)
   that defines the UI_*_IMPL gates once. Only the host layer - which differs
   per build - is defined here. */
#define SQLO_HOST_IMPL
/* The interactive build is the only one that may ask the operating system for a
   path: the headless harness has no shell to answer, and a screenshot test that
   opened a real dialog would hang the machine running it. Everywhere else
   sqlo_path_pick returns 0 without touching the arguments and ui.h draws its own
   path box - the same code path the headless build exercises, so the dialog in
   the screenshots is the one Linux users see. */
#define SQLO_HOST_NATIVE_PICK
#include "host.h"
#include "ui.h"
/* the remembered window: position, size and the two splitter positions, kept
   in window.ini under the config directory. Desktop-only: the headless harness
   has no window and never reads or writes the file. */
#include "ui_window.h"

static RGFW_window* gWin;          /* for the clipboard hooks below */
/* window.ini, resolved once at startup through dat_config_file (the same
   folder and the same SQLO_CONFIG_DIR override connections.ini answers to).
   Empty when no config folder was found: a session then remembers nothing,
   which is the silent answer. */
static char gWinFile[NG_PATH_MAX];
static sqlo_host    H;
static sqlo_app     A;
static float        gScale = 1.0f;   /* device pixels per logical pixel, from the monitor */

/* How big the monitor says a pixel is. RGFW reports it as the monitor's scale,
   which is what the desktop's "make text bigger" slider is a multiple of: 1.5
   there is 144 dpi, and 144/96 is 1.5 here. Nothing is guessed from the screen
   size - the number comes from the display, and if the display does not say, the
   answer is 1 and everything stays the size it always was. */
static float monitor_scale_of(RGFW_monitor* m) {
    /* SQLon follows the display, and a display that says nothing gets 1. The
       way to say something on every desktop is to say it yourself: SQLO_SCALE is
       there for the person whose desktop reports a number that does not match the
       one they set, and for the test that wants a 2x display without one. */
    const char* e = getenv("SQLO_SCALE");
    if (e && *e) {
        float v = (float)atof(e);
        if (v > 0.0f) return v;
    }
    float x = 1.0f, y = 1.0f;
    if (!m) return 1.0f;
    if (!RGFW_monitor_getScale(m, &x, &y) || x <= 0.0f) return 1.0f;
    return x;
}

/* A window's size is asked for in the units the person means - "1280 wide" is
   1280 logical pixels - and given to the window system in the pixels it has.
   On a 2x display that is 2560. */
static int dev_px(int logical) { return (int)((float)logical * gScale + 0.5f); }

/* Ask the window how big it is, and follow it. winW/winH are the pixels the
   renderer draws into; logW/logH are the units the layout arranges itself in.
   They are the same size twice: once because the window was asked for that, and
   once because the window manager felt like it. */
static int gMax = 0;    /* the window is maximised right now */
static int gRestorePend = 0;    /* a restore was asked for; the geometry lands on
                                   the frame the WM's state answer arrives */
static struct { int x, y, w, h; } gDragRect;   /* the window at drag start; the
                                   rect restore goes back to */
/* The frame the window style grew around the surface on Win32 (outer minus
   client), and what the three places that turn an asked-for size into a window
   size (the monitor-scale resize, the DPI-change resize, the drag tick) add, so
   the client area keeps the size the layout and window.ini speak instead of the
   window's: zero on X11, which wears no frame. On Win32 the style fix measures
   it, and the narrow block after the subclass re-measures it from the rects the
   window actually wears once the WM_NCCALCSIZE narrow has taken effect - the
   measured frame, not the AdjustWindowRectEx delta, is what the conversions
   need. */
static int gWinFrameW = 0, gWinFrameH = 0;
static void follow_window(int* winW, int* winH, int* logW, int* logH) {
    int w = 0, h = 0;
    RGFW_window_getSize(gWin, &w, &h);
#ifdef _WIN32
    /* The system's own maximise (Win+Up, the taskbar's button) arrives as a size
       change, not as an event this loop reads. The zoomed flag is local, so
       asking costs nothing and the strip's button stays honest about what the
       window is doing. */
    if (gWin) {
        int z = IsZoomed(gWin->src.window) ? 1 : 0;
        if (z != gMax) { gMax = z; A.maximized = z; A.dirty = 1; }
    }
#else
    /* The WM's own maximise (a key binding, the WM's button) arrives as a
       _NET_WM_STATE property event and RGFW keeps the flag current; asking
       costs nothing, so the strip's button and the edge bands stay honest on
       X11 the way IsZoomed keeps them honest on Win32. */
    if (gWin) {
        int z = RGFW_window_isMaximized(gWin) ? 1 : 0;
        if (z != gMax) { if (getenv("SQLO_CLICKDBG")) fprintf(stderr, "max: z changed %d -> %d\n", gMax, z); gMax = z; A.maximized = z; A.dirty = 1; }
        if (gRestorePend && getenv("SQLO_CLICKDBG")) fprintf(stderr, "max: pend waiting z=%d\n", z);
        /* A restore asked for while the window was up lands on the frame the WM
           answers the state removal: before that answer the window is still
           maximised and a resize snaps back over it, after it the WM has often
           restored the geometry itself - and when it has not (a WM that drops
           the state but keeps the size), this is the frame that puts the saved
           rect back. One frame late is the whole point of waiting here. */
        if (gRestorePend && !z) {
            gRestorePend = 0;
            int cw = 0, ch = 0;
            RGFW_window_getSize(gWin, &cw, &ch);
            if (getenv("SQLO_CLICKDBG")) fprintf(stderr, "max: pend landed, applying %d,%d %dx%d (now %dx%d)\n", gDragRect.x, gDragRect.y, gDragRect.w, gDragRect.h, cw, ch);
            if (gDragRect.w > 0 && (cw != gDragRect.w || ch != gDragRect.h)) {
                RGFW_window_move(gWin, gDragRect.x, gDragRect.y);
                RGFW_window_resize(gWin, gDragRect.w, gDragRect.h);
            }
        }
    }
#endif
    /* The layout follows the size the window actually reports, captured before the
       renderer's floor below. A minimized window reports an icon-sized or zero
       rectangle - WM_SIZE delivers 0x0 on Win32, and X11 can deliver the icon
       geometry - and flooring that up before ui_resize is what clamps the user's
       splits to their floors; the clamp is one-way, so the restored size never
       brings them back. ui_resize's own floor rejects the bogus size, so the
       splits wait for the restored size instead of collapsing. */
    int layoutW = (int)((float)w / gScale);
    int layoutH = (int)((float)h / gScale);
    /* the window manager drags a window in pixels; the layout wants the smallest
       size it may draw at, in its own units */
    if (dev_px(400) > w) w = dev_px(400);
    if (dev_px(300) > h) h = dev_px(300);
    if (w == *winW && h == *winH) return;
    *winW = w; *winH = h;
    *logW = (int)((float)w / gScale);
    *logH = (int)((float)h / gScale);
    ui_resize(&A, layoutW, layoutH);
}

/* The frame's shared state. The loop in main owns most of it, but a frame drawn from
   inside the window proc needs the same numbers, so they are not main's locals. */
static int    gWinW, gWinH;          /* pixels the framebuffer actually has */
static int    gLogW, gLogH;          /* units the layout works in */
static long   gFrames = 0;
static double gPrev = 0.0;           /* when the last frame started, on the wall clock */
static char   gLastTitle[512] = "";
static int    gInFrame = 0;          /* a frame is being drawn right now */
static int    gResizeDebug = 0;      /* SQLO_RESIZE_DEBUG: say every size asked for */
/* The resize gate. A window manager drag-resizing, tiling or streaming configure
   events delivers dozens of size events a second; answering each one with a frame
   spends the frame rate - and the frost snapshot that rides on every new size -
   at the window system's rate instead of the screen's. One gate bounds both roads
   that can draw: the callback below, which on Win32 is the only road during a
   modal sizing drag, and the loop in main, which on X11 runs continuously. An
   event that arrives while the gate is occupied leaves the pending flag; whichever
   road next finds the gate clear draws one frame at the window's current size -
   the latest size, not the one the event carried - so the picture is never more
   than one gate interval stale, a single resize is still answered at once (the
   gate is occupied only for its interval after a size-driven frame), and a stream
   of sizes is answered as fast as frames can be drawn, not as fast as sizes
   arrive. */
#define SQLO_RESIZE_GATE_MS 16.0
static double gResizeGateMs = 0.0;   /* when the last size-driven frame ran */
static int    gResizePend = 0;       /* a size event arrived inside the gate */

static void apply_cursor(int which);   /* the host's cursor, set below */

/* The process's own CPU time in milliseconds: user and system, this process and
   its threads only. Windows: GetProcessTimes, in 100 ns units. Everywhere else:
   getrusage, the same two numbers the kernel keeps per process. The F6 overlay
   reads this once when a measurement window closes - never per frame, because a
   clock read per frame is a syscall per frame. */
static double sqlo_process_cpu_ms(void) {
#if defined(_WIN32)
    FILETIME created, exited, kern, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kern, &user)) return 0.0;
    ULARGE_INTEGER u, k;
    u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
    k.LowPart = kern.dwLowDateTime; k.HighPart = kern.dwHighDateTime;
    return (double)(u.QuadPart + k.QuadPart) / 10000.0;
#else
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
    return (double)ru.ru_utime.tv_sec * 1000.0 + (double)ru.ru_utime.tv_usec / 1000.0
         + (double)ru.ru_stime.tv_sec * 1000.0 + (double)ru.ru_stime.tv_usec / 1000.0;
#endif
}

/* One frame, said once. Called from the loop in main and from the window
   system's own callback below - two different moments: the loop runs when this
   program decides to draw, the callback when the window system decides this
   program has been asked for a picture and is not listening to its own loop (see
   on_window_event). A second copy of the drawing half is how the two would drift
   apart - one drawing at a remembered size, the other at the window's real one. */
static void run_frame(void) {
    double now = ng_now_ms();
    gInFrame = 1;
    double frameSpan = now - gPrev;    /* what the last frame actually took */
    float dt = (float)((now - gPrev) / 1000.0);
    gPrev = now;
    if (dt > 0.25f) dt = 0.25f;

    char title[512];
    ui_window_title(&A, title, (int)sizeof(title));
    if (strcmp(title, gLastTitle)) { RGFW_window_setName(gWin, title); snprintf(gLastTitle, sizeof(gLastTitle), "%s", title); }

    /* The overlay's frame span is the wall time since the previous frame; its CPU
       percentage comes from the process clock, read once per measurement window
       inside ui_hud_note - not from a measurement taken around this frame's work,
       which would stop at the swap and miss the CPU the picture itself costs. */
    ui_frame(&A, now, dt);
    apply_cursor(A.cursor);
    /* The framebuffer IS the window, so the window is asked what it is every
       frame rather than remembered from the last thing we asked it to be. A
       window manager that maximises, tiles or shoves the window somewhere does
       not always send the message the handler above waits for - and drawing at
       one size into a window of another leaves the picture down one side of a
       black band. */
    follow_window(&gWinW, &gWinH, &gLogW, &gLogH);
    sqlo_host_begin(&H, 0, gWinW, gWinH, gScale);
    ng_gpu_clear(&H.gpu, th_bg);
    ui_draw(&A);
    ng_gpu_flush(&H.gpu);
    ui_hud_note(&A, frameSpan);
#if defined(_WIN32) && !defined(SQLO_GPU_D3D11)
    RGFW_window_swapBuffers_OpenGL(gWin);
#elif defined(_WIN32)
    ng_gpu_dx11_present(&H.gpu);
    /* Device removed (TDR, driver reset, GPU taken away): the backend has
       already printed the reason once; the refuse-don't-crash policy ends
       the process here, with a dialog for the double-clicked case. */
    if (ng_gpu_dx11_removed(&H.gpu)) {
        if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_CHAR)
            MessageBoxA(NULL, "The graphics device was lost (driver reset or GPU removal). "
                              "SQLon is closing.", "SQLon", MB_OK | MB_ICONERROR);
        exit(1);
    }
#elif defined(__APPLE__)
    RGFW_window_swapBuffers_OpenGL(gWin);
#else
    RGFW_window_swapBuffers_EGL(gWin);
#endif
    gFrames++;
    gInFrame = 0;
}

/* A refresh or resize that arrives while this program is not running its own
   frame loop is drawn here, in the call that delivered it. On Windows that is
   the whole point: a drag of a corner runs inside DefWindowProc's modal sizing
   loop, messages are dispatched but control never returns to main's loop, so an
   event queued for that loop is a message nobody reads. The window proc is a
   different road in - WM_TIMER (which the resize keeps up for exactly this) and
   WM_SIZE reach this function, and drawing here is what makes the picture follow
   the pointer instead of waiting for the button to come up. The guard is not for
   the drag; it is for the ordinary frame: this callback fires while run_frame
   is pumping events of its own, and drawing a second picture inside a picture
   would swap buffers in the middle of a frame. The gate - declared with the shared
   state above - is what keeps a drag's stream of sizes from becoming a stream of
   frames. */
static void on_window_event(const RGFW_event* e) {
    if (gInFrame) return;
    if (e->type != RGFW_windowRefresh && e->type != RGFW_windowResized) return;
    /* SQLO_RESIZE_DEBUG prints every size this road in is asked to draw, which is the
       way to tell, on a machine this one cannot drive, whether the window system sends a
       run of sizes during a drag or one at the end. A stream of them means the frame
       loop is not the thing that was missing. */
    if (gResizeDebug) {
        int w = 0, h = 0;
        RGFW_window_getSize(gWin, &w, &h);
        printf("resize: %s event, window is %dx%d, drawing frame %ld\n",
               e->type == RGFW_windowRefresh ? "refresh" : "size", w, h, gFrames + 1);
        fflush(stdout);
    }
#ifdef _WIN32
    /* The Win32 road draws, rate-limited: during a modal sizing drag this callback
       is the only road that can put a picture on the window, and it is the gate -
       not the event stream - that sets how often. The resize keeps its timer up,
       so the next event past the gate finds it here again; the loop is not running
       inside the modal loop, so no second road races this one during a drag. */
    double now = ng_now_ms();
    if (now - gResizeGateMs < SQLO_RESIZE_GATE_MS) { gResizePend = 1; return; }
    gResizeGateMs = now;
    gResizePend = 0;
    run_frame();
#else
    /* The X11 road leaves the size to the loop: main's loop runs continuously and
       answers the pending flag at the same gated rate, so one place answers a size
       event and a stream is bounded there as well as on the road that must draw. */
    gResizePend = 1;
#endif
}

/* --------------------------------------------------------------- placing -- */
/* Where a window of the given device-pixel size should live: centred on the
   primary monitor's work area (the area the window manager leaves after panels
   and docks), or at the area's top-left corner asking for maximise when it does
   not fit. Used BOTH for the coordinates handed to RGFW_createWindow (so the
   first visible frame is already centred) and by place_window after creation
   (which then only has the maximise case left to do). If nothing is known about
   the display, the fallback leaves placement to the window manager, which will
   at least do something sensible. */
static void placement_for(int w, int h, int* x, int* y, int* maximise) {
    /* RGFW_getMonitors() asks RGFW_getMonitorsPtr() for a count with a NULL
       buffer, which that function asserts against, so the pointers are fetched
       into a zeroed array and the first slot tells us whether anything was
       found at all. */
    RGFW_monitor* mons[8];
    size_t n = 0;
    for (int i = 0; i < 8; i++) mons[i] = NULL;
    *x = 60; *y = 60; *maximise = 0; /* the old hardcoded corner: the fallback */
    if (!RGFW_getMonitorsPtr(8, mons, &n)) return;
    RGFW_monitor* m = RGFW_getPrimaryMonitor();
    if (!m) m = mons[0];
    if (!m) return;

    int mx = 0, my = 0, mw = 0, mh = 0;
    if (!RGFW_monitor_getWorkarea(m, &mx, &my, &mw, &mh) || mw <= 0 || mh <= 0) return;

    if (w > mw || h > mh) {
        *x = mx; *y = my; *maximise = 1;
    } else {
        *x = mx + (mw - w) / 2;
        *y = my + (mh - h) / 2;
    }
}

/* the rect a maximise would leave; restore goes back to it */
static void place_remember(int x, int y, int w, int h) {
    gDragRect.x = x; gDragRect.y = y; gDragRect.w = w; gDragRect.h = h;
}

static void place_window(RGFW_window* win, int w, int h) {
    int x = 60, y = 60, maximise = 0;
    placement_for(w, h, &x, &y, &maximise);
    if (!maximise) { RGFW_window_move(win, x, y); return; }
    RGFW_window_move(win, x, y);
    /* the rect a restore would go back to, clamped to what fits: the default
       that did not fit the work area would otherwise restore off-screen */
    {
        int mx2 = 0, my2 = 0, mw2 = 0, mh2 = 0;
        RGFW_monitor* m = RGFW_getPrimaryMonitor();
        RGFW_monitor* mons2[8];
        size_t n2 = 0;
        for (int i = 0; i < 8; i++) mons2[i] = NULL;
        if (!m && RGFW_getMonitorsPtr(8, mons2, &n2)) m = mons2[0];
        int cw = w, ch = h;
        if (m && RGFW_monitor_getWorkarea(m, &mx2, &my2, &mw2, &mh2) && mw2 > 0 && mh2 > 0) {
            if (cw > mw2) cw = mw2;
            if (ch > mh2) ch = mh2;
            x = mx2 + (mw2 - cw) / 2;
            y = my2 + (mh2 - ch) / 2;
        }
        place_remember(x, y, cw, ch);
    }
    RGFW_window_maximize(win);
    A.maximized = 1;
    gMax = 1;
    printf("SQLon: %dx%d does not fit the work area - maximising\n", w, h);
}

/* The work area of the monitor a remembered position is on, in logical
   pixels - the area a restored window is clamped into. The monitor whose work
   area holds the remembered point wins (the second display a window was last
   dragged onto); when no monitor holds the point - one unplugged since the
   last session, or a coordinate no display answers to - the primary's does.
   Zero width answers "nothing could be read" and the caller falls back to
   the centred default. */
static void restore_workarea(int lx, int ly, int* wx, int* wy, int* ww, int* wh) {
    RGFW_monitor* mons[8];
    size_t n = 0;
    for (int i = 0; i < 8; i++) mons[i] = NULL;
    *wx = 0; *wy = 0; *ww = 0; *wh = 0;
    /* the containment test happens in the pixels the monitors speak */
    int px = dev_px(lx), py = dev_px(ly);
    RGFW_monitor* found = NULL;
    if (RGFW_getMonitorsPtr(8, mons, &n)) {
        /* RGFW_getMonitorsPtr writes max into *len, not the number of monitors
           it found, so the tail of the array stays NULL: the walk stops at the
           first empty slot rather than asking RGFW about a monitor that is not
           there (its own assert would take the process down with it). */
        for (size_t i = 0; i < n && !found && mons[i]; i++) {
            int mx, my, mw, mh;
            if (!RGFW_monitor_getWorkarea(mons[i], &mx, &my, &mw, &mh) || mw <= 0 || mh <= 0) continue;
            if (px >= mx && px < mx + mw && py >= my && py < my + mh) found = mons[i];
        }
    }
    if (!found) found = RGFW_getPrimaryMonitor();
    if (!found) return;
    int mx, my, mw, mh;
    if (!RGFW_monitor_getWorkarea(found, &mx, &my, &mw, &mh) || mw <= 0 || mh <= 0) {
        /* A display that answers no work area - a headless or virtual one -
           still has bounds of its own, and a window clamped into those is a
           window on the screen; forgetting the remembered rect over that is
           the last resort, not the first. This is what RGFW's own generic
           getWorkarea answers where there is no work area to ask about. */
        mx = found->x; my = found->y; mw = found->mode.w; mh = found->mode.h;
    }
    if (mw <= 0 || mh <= 0) return;
    *wx = (int)((float)mx / gScale);
    *wy = (int)((float)my / gScale);
    *ww = (int)((float)mw / gScale);
    *wh = (int)((float)mh / gScale);
}

/* ---------------------------------------------------------------- cursor -- */
/* The UI decides which cursor it wants (the headless harness sees the same
   value in `dump`); this only maps it onto a system cursor, and only when it
   actually changes - setting the cursor is a round trip to the window system on
   every call. */
static void apply_cursor(int c) {
    static int last = -1;
    if (!gWin || c == last) return;
    last = c;
    RGFW_mouseIcon ic;
    switch (c) {
        case SQLO_CUR_IBEAM:    ic = RGFW_mouseIbeam;     break;
        case SQLO_CUR_SIZE_WE:  ic = RGFW_mouseResizeEW;  break;
        case SQLO_CUR_SIZE_NS:  ic = RGFW_mouseResizeNS;  break;
        case SQLO_CUR_SIZE_NWSE: ic = RGFW_mouseResizeNWSE; break;
        case SQLO_CUR_SIZE_NESW: ic = RGFW_mouseResizeNESW; break;
        case SQLO_CUR_HAND:     ic = RGFW_mousePointingHand; break;
        default:                ic = RGFW_mouseArrow;     break;
    }
    RGFW_window_setMouseStandard(gWin, ic);
}

/* ------------------------------------------------- hand-decorated window -- */
/* The window wears no frame of its own: the chrome strip in the surface carries
   the title, the menus and the three window buttons, and the pointer's bands at
   the edges and corners resize. The UI hit-tests all of that and asks through
   sqlo_win_hook; this is the other half - the window system's answer.

   Win32 answers with the shell's own move/size loops, and that is the whole
   point of the shape below. The shell offers Snap Assist's drag-to-edge regions,
   the Win11 snap layouts and FancyZones only inside the move/size loops it
   drives itself - the modal loop DefWindowProc runs for a WM_NCLBUTTONDOWN over
   a caption or a sizing frame. An app that drags with its own SetWindowPos loop
   (the SetCapture + GetCursorPos path below) is a loop the shell never sees as
   a move-in-progress, and none of those offers ever appears. So on Win32 the
   window is subclassed (sqlo_wndproc, installed at creation): WM_NCHITTEST
   answers HTCAPTION over the strip's draggable field and the HT edge codes over
   the 7 px bands - the UI's own geometry asked through ui_win_hit_at, so the
   hit test and the press can never disagree - and everything else falls through
   to RGFW's proc. A press there arrives as WM_NCLBUTTONDOWN from the system
   itself, RGFW's "half-second pause" re-ask of WM_NCHITTEST lands on this same
   subclass and answers HTCAPTION, and DefWindowProc's loop - the one the shell
   watches - runs. win_hook's UI_WIN_DRAG/UI_WIN_RESIZE post the same message
   for any press the hit test leaves to the UI, so the native loop starts on
   that road too.

   The manual loop - the hook latches the window's rect and the pointer's screen
   position, captures the pointer, and win_drag_tick moves or resizes by the
   pointer's total delta until the button comes up - is X11's road: the window
   manager there has no move loop of its own to join, and XQueryPointer +
   XGrabPointer ride the pointer's own events. On Win32 the same loop is kept as
   the field fallback SQLO_WIN_DRAG=manual restores (the hit test then answers
   nothing and the press reaches the UI, which asks for the latch): the native
   route is the live one on Win32, argued above, and the manual one is what the
   program falls back to if a machine ever proves the native route unavailable.
   It failed once here for a different reason - RGFW's WM_NCLBUTTONDOWN branch
   re-asked WM_NCHITTEST of an undecorated WS_POPUP, which never answered
   HTCAPTION - and the style fix plus this subclass are what answer it now. */
static int gQuit = 0;   /* the close button asked for the end */
static int gDrag = 0;   /* 1 a move, 2+zone a resize, 0 none - X11's road, and
                           Win32's SQLO_WIN_DRAG=manual fallback */
static int gDragPx = 0, gDragPy = 0;           /* the pointer at drag start, screen px */

/* The window as the next start should find it, captured for window.ini. The
   roads that reach here at the moments worth writing down - the end of a window
   drag, the end of a resize, the end of a splitter drag, the end of a shell-
   driven move or size (WM_EXITSIZEMOVE in the subclass below), and the quit
   below - and nowhere else: nothing on the render path writes. The window
   system's pixels become logical ones here, the units the file holds. A
   maximised window writes the rect restore would go back to (gDragRect), not
   the maximised bounds: the next start opens restored, and gDragRect is left
   exactly as the maximize machinery keeps it - this function only reads it. */
static void win_geom_save(void) {
    if (!gWinFile[0] || !gWin) return;
    ui_winrec r;
    memset(&r, 0, sizeof r);
    int x = 0, y = 0, w = 0, h = 0;
    RGFW_window_getPosition(gWin, &x, &y);
    RGFW_window_getSize(gWin, &w, &h);
    if (gMax && gDragRect.w > 0 && gDragRect.h > 0) {
        x = gDragRect.x; y = gDragRect.y; w = gDragRect.w; h = gDragRect.h;
    }
    int lw = (int)((float)w / gScale + 0.5f);
    int lh = (int)((float)h / gScale + 0.5f);
    /* a minimized or icon-sized window reports a rect that is not the
       window's; the floor ui_resize holds is the one worth remembering -
       below it the rect is dropped and only the splits are written */
    if (lw >= NG_WIN_MIN_W && lh >= NG_WIN_MIN_H) {
        r.haveRect = 1;
        r.x = (int)((float)x / gScale + 0.5f);
        r.y = (int)((float)y / gScale + 0.5f);
        r.w = lw; r.h = lh;
    }
    if (A.explorerW > 0 && A.resultsH > 0) {
        r.haveSplits = 1;
        r.explorerW = A.explorerW;
        r.resultsH = A.resultsH;
        r.resultsSet = A.resultsSet;
    }
    if (!r.haveRect && !r.haveSplits) return;
    static char text[NG_WIN_FILE_MAX];
    char why[NG_MSG_MAX] = "";
    ui_win_save(gWinFile, &r, text, (int)sizeof text, why, (int)sizeof why);
}

/* Where the pointer is, in screen pixels - the space gDragRect lives in and
   the space RGFW_window_move/resize speak. Win32: GetCursorPos, physical
   pixels on a per-monitor-aware process. X11: the pointer's root-window
   coordinates, which are X11's screen pixels. A failed query leaves the last
   position in place: the next tick then sees no delta and moves nothing. */
static void win_pointer(int* px, int* py) {
#ifdef _WIN32
    POINT p;
    if (GetCursorPos(&p)) { *px = p.x; *py = p.y; }
#elif defined(__APPLE__)
    /* Never reached on macOS: the native title bar owns move and resize
       (argued at win_hook), so the manual pointer loop is never entered and
       gDrag stays 0. A no-op that leaves the shared drag code below
       compiling. */
    (void)px; (void)py;
#else
    Display* dpy = (Display*)RGFW_getDisplay_X11();
    Window root, child; int rx, ry, wx, wy; unsigned mask;
    if (XQueryPointer(dpy, RootWindow(dpy, DefaultScreen(dpy)), &root, &child,
                      &rx, &ry, &wx, &wy, &mask)) { *px = rx; *py = ry; }
#endif
}

#ifdef _WIN32
/* ------------------------------------------------- the shell's own loops --- */
/* The subclass that lets the shell's move/size loops - and everything the
   shell offers inside them - see this window. Installed once at creation
   (SetWindowLongPtrW GWLP_WNDPROC; RGFW's proc stays the delegate), it answers
   the messages listed below and forwards the rest:

   WM_NCHITTEST - the hit test the shell asks before every press and every
     cursor change. The UI's own geometry answers it through ui_win_hit_at
     (ui_misc.h): the strip's draggable field is HTCAPTION, the 7 px bands are
     the HT edge and corner codes, and a point that belongs to a menu, a window
     button, a live scroll bar, an open modal or the plain client falls through
     to RGFW's proc - DefWindowProc then answers HTCLIENT and the press reaches
     the UI as it always did. With the codes answered here, a press on the
     strip or a band arrives as WM_NCLBUTTONDOWN from the system itself, and
     DefWindowProc's modal move/size loop - the loop the shell watches to offer
     Snap Assist, the snap layouts and FancyZones - runs on it. RGFW's own
     WM_NCLBUTTONDOWN branch re-asks WM_NCHITTEST at the message's lParam; that
     re-ask lands on this same proc and answers the same code, which is what
     the old undecorated WS_POPUP could never do.

   WM_MOVE / WM_SIZE - the window's last non-maximised rect, and the rect the
     restore goes back to when the shell maximises. The rect the window measures
     when the maximised size arrives is already the maximised bounds, and the
     system's own placement is not guaranteed to follow the roads this program
     moves the window by (the startup placement is a SetWindowPos), so the rect
     is tracked here instead: every move and size while the window is neither
     minimised nor zoomed is measured, and the maximise capture reads that
     tracked rect - the frame the style fix grew around the surface comes off,
     so what is remembered is the surface's rect, the units window.ini speaks.

   WM_EXITSIZEMOVE - the shell has left the window where it left it: the zoomed
     flag is re-read (the frame loop is blocked inside the modal loop and would
     not see the change otherwise), and window.ini is written at the moment a
     move or a resize ends, the same point the manual loop's release writes at.

   WM_GETMINMAXINFO - the resize floors (the manual loop's 400x300, the layout's
     own) in the shell's language, so a shell-driven resize cannot run the
     window through them either.

   WM_ERASEBKGND - the erase of an exposed client. The shell would answer it
     with the window class's brush, and RGFW registers that brush black: the
     dark scheme's answer, and a black band over the light theme wherever the
     client is exposed without one of this program's frames landing over it -
     the window's first moments, a modal resize, a recomposition. The erase
     takes the live palette's background, the colour run_frame's own clear
     paints, so an exposed region is the theme's paper and not the night's.
     th_pal is read here, at message time, so a theme switched at runtime is
     erased with the scheme it switched to.

   WM_NCCALCSIZE - the top ring's share of the window rect, the thin band's
     fix. The style fix below asks the shell for the sizing frame, and on
     Windows 10/11 that frame is a ring the window keeps around the surface:
     measured on Windows 11 24H2 at 100% scale it is 8px on the sides and
     bottom and 31px on top - the deep band the narrow road thins. Where
     the shell asks for a client computation (wParam set), DefWindowProc's own
     answer fills rgrc[0] and then only the top boundary moves: the client's
     top edge comes up to the side ring's width, the remaining top ring
     matches the sides and bottom, and every other edge keeps the shell's own
     computation. The whole-window-as-client answer of the reverted attempt is not worn:
     the ring keeps existing as non-client (the paint
     and the hit test both ride it), the frame stays invariant under resize -
     the shell recomputes rgrc on every sizing step and the narrow answers the
     same way each time - and the startup block after the subclass applies the
     narrow to the window that is up, re-measures the frame around the
     surface and takes the window back down by exactly the narrowing, so the
     client lands on the pixels asked for and window.ini keeps remembering the
     surface without a drift per start. SQLO_WIN_NC=system leaves the shell's
     computation alone - the shell frame.

   WM_NCPAINT - the frame ring's colour. The style fix below asks the shell for
     the sizing frame, and on Windows 10/11 that frame is a ring the window
     keeps around the surface: measured on Windows 11 24H2 at 100% scale it is
     8px on the sides and bottom and 31px on top. Nothing in the program
     painted that ring - RGFW registers its class brush black and neither
     RGFW's proc nor this one ever answered WM_NCPAINT - so every road that
     exposes it (the window's first moments, a recomposition, a capture) filled
     it with the class brush's night: the black band over the menu row,
     invisible in the dark scheme where the ring's black and
     the chrome's black agree. This case paints the ring with the live
     palette's paper at message time, read exactly like the erase case, so what
     the exposure shows is the theme and not the class brush's night. The ring
     itself is left to the shell's computation - narrowed on top by the case
     above, paper-coloured here - not removed: an earlier attempt answered
     WM_NCCALCSIZE with the whole window rect (the borderless-window hack) to
     make the ring stop existing, and that desynced the resize and move
     geometry the moment the shell's sizing and move loops ran. Drawing the surface at a negative Y is not the tool and could not
     be: the swapchain and the render target are the client's size and every
     scissor is clamped to the viewport, so a draw outside the client is
     clipped away - the ring is GDI and DWM's territory, not the surface's. The
     shell keeps the style's semantics (buttons, snap, sizing) and this
     subclass keeps answering the pointer's bands, so resize from the top edge
     and the corners is the same road it was over the thinner ring.

   WM_DPICHANGED - the display under the window changed its count of a pixel.
     The delegate answers it (RGFW queues the scale event, DefWindowProc takes
     the shell's suggested rect); this case raises the frame flag and invalidates
     the whole client, so no strip is left showing the old picture or the class
     brush's black while the loop re-bakes and re-sizes - the belt against a
     dark band over the light theme on a real GPU.

   SQLO_WIN_DRAG=manual switches the hit test off - the hit test answers
   nothing, presses reach the UI, and the manual loop below drives the window -
   the field fallback, argued in the hand-decorated-window block above. The rest
   of the subclass runs in both roads: the tracked rect and the floors are read
   by the shell whichever loop moves the window. */
static WNDPROC gRgfwProc = NULL;    /* RGFW's window proc, the delegate */
static int gWinDragManual = -1;     /* SQLO_WIN_DRAG=manual: -1 unset, else the answer */
static struct { int x, y, w, h; } gWinNormal;   /* the window's last non-maximised
                                                   rect, physical pixels */
static int gWinNormalHave = 0;      /* the tracked rect is measured, not stale */

/* the manual loop's switch, read once: SQLO_WIN_DRAG=manual restores the
   SetCapture/SetWindowPos road (X11's own road) on Win32; anything else -
   and unset - is the native route, the live one */
static int sqlo_win_drag_manual(void) {
    if (gWinDragManual < 0) {
        const char* e = getenv("SQLO_WIN_DRAG");
        gWinDragManual = (e && strcmp(e, "manual") == 0) ? 1 : 0;
    }
    return gWinDragManual;
}

/* The frame's three roads, read once from SQLO_WIN_NC. The custom frame is the
   live one: the client IS the whole window (WM_NCCALCSIZE answers zero), the
   shell's frame is intercepted rather than worn - the hit test, the maximise
   inset and the DWM edge all ride the app's own geometry - and the strip's
   draggable field and the sizing bands keep the press roads the narrow road
   had. SQLO_WIN_NC=narrow restores the thin ring; SQLO_WIN_NC=system
   restores the shell frame. The switch gates the WM_NCCALCSIZE answer,
   the hit test, the maximise inset and the startup block that puts the window
   up. */
enum { SQLO_WIN_NC_CUSTOM = 0, SQLO_WIN_NC_NARROW, SQLO_WIN_NC_SYSTEM };

/* The custom frame's sizing band: the outermost pixels of every edge answer
   their HT resize code, the corners answer theirs, and the rest of the strip
   is the caption's. The top strip's cursor: the top
   edge keeps its resize road, but thinned to the outermost 4 px - at 8 the
   resize band and the caption's drag were a wide mix of cursors across the
   title row's 32 px (the "cursor fragmentation"), and
   the thin band leaves the strip's field as drag and its menu titles and
   window buttons as the arrows they are. The chrome check in sqlo_win_ui_hit
   runs before the bands, so a menu title or a window button keeps its press
   even inside these 4 px. test/test_winhit.c's matrix_custom and
   tools/winncprobe.c's CUSTOM_BAND mirror this value. */
#define SQLO_WIN_BAND 4

static int sqlo_win_nc_mode(void) {
    static int cached = -1;
    if (cached < 0) {
        const char* e = getenv("SQLO_WIN_NC");
        cached = (e && strcmp(e, "narrow") == 0) ? SQLO_WIN_NC_NARROW
               : (e && strcmp(e, "system") == 0) ? SQLO_WIN_NC_SYSTEM
               : SQLO_WIN_NC_CUSTOM;
    }
    return cached;
}

/* a UI_WINZONE_* as the HT code the size loop reads; 0 when there is none */
static int sqlo_zone_ht(int zone) {
    switch (zone) {
        case UI_WINZONE_N:  return HTTOP;
        case UI_WINZONE_S:  return HTBOTTOM;
        case UI_WINZONE_W:  return HTLEFT;
        case UI_WINZONE_E:  return HTRIGHT;
        case UI_WINZONE_NW: return HTTOPLEFT;
        case UI_WINZONE_NE: return HTTOPRIGHT;
        case UI_WINZONE_SW: return HTBOTTOMLEFT;
        case UI_WINZONE_SE: return HTBOTTOMRIGHT;
        default: return 0;
    }
}

static LRESULT CALLBACK sqlo_wndproc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_NCHITTEST: {
            if (!sqlo_win_drag_manual() && gWin) {
                /* the hit test's point is screen pixels; the client is the
                   space the layout and ui_win_hit_at speak, and the scale is
                   the same one every other conversion in this file uses */
                POINT pt; pt.x = GET_X_LPARAM(l); pt.y = GET_Y_LPARAM(l);
                ScreenToClient(h, &pt);
                int lx = (int)((float)pt.x / gScale);
                int ly = (int)((float)pt.y / gScale);
                int hit;
                if (sqlo_win_nc_mode() == SQLO_WIN_NC_CUSTOM) {
                    /* the custom frame: a zoomed window answers nothing here -
                       the bands and the caption are skipped while maximised, so
                       the whole window is client and the strip's own button is
                       the only road to restore. Unzoomed, the app's geometry
                       answers through the hook: the 4 px bands and the corners
                       resize, the strip's draggable field drags, and a menu
                       title or a window button keeps its press. */
                    if (IsZoomed(h)) break;
                    hit = sqlo_win_ui_hit(&A, lx, ly, SQLO_WIN_BAND);
                } else {
                    hit = ui_win_hit_at(&A, lx, ly);
                }
                int code = (hit == UI_WINHIT_CAPTION) ? (int)HTCAPTION
                                                      : sqlo_zone_ht(hit);
                if (code) return code;
            }
            break;
        }
        case WM_NCCALCSIZE: {
            /* The narrow - the top ring's share of the window rect. The style
               fix below asks the shell for the sizing frame, and on Windows
               10/11 that frame is a ring the window keeps around the surface:
               measured on Windows 11 24H2 at 100% scaling it is 8px on the
               sides and bottom and 31px on top - the deep band the narrow road
               thins. Where the shell asks for a client computation
               (wParam set), the shell's own answer fills rgrc[0] first -
               DefWindowProc, not the delegate: the client computation is the
               shell's - and then only the top boundary moves: the client's
               top edge comes up to the side ring's width, so the remaining
               top ring matches the sides and bottom, which are left exactly
               as the shell computed them. The answer zero stands for the
               narrowed rect. The whole-window-as-client answer of the reverted
               attempt is not worn: every other edge keeps the
               shell's own computation, the ring keeps existing (paint and
               hit-test both ride it), and the frame stays invariant under
               resize - the shell recomputes rgrc on every sizing step and the
               narrow answers the same way each time, so the client grows by
               exactly what the window grows by. The query (w == 0) and
               SQLO_WIN_NC=system leave the shell's computation alone. */
            if (w) {
                int mode = sqlo_win_nc_mode();
                if (mode == SQLO_WIN_NC_CUSTOM) {
                    /* the custom frame: the client IS the whole window. The
                       shell's sizing frame never becomes a ring - the hit test,
                       the maximise inset and the DWM edge all ride the app's
                       own geometry - and the frame stays invariant under resize
                       because there is no frame to keep. SQLO_WIN_NC=narrow and
                       =system leave this answer alone.
                       Maximised, the shell's rect runs past the monitor's work
                       area by the invisible sizing frame, so a whole-window
                       client would have its top and left edges clipped off-
                       screen; the client is set to the work area here instead,
                       the frame metrics the inset is made of, so the whole
                       surface lands on the work area and nothing is lost. */
                    if (IsZoomed(h)) {
                        NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)l;
                        MONITORINFO mi;
                        mi.cbSize = sizeof(mi);
                        if (p && GetMonitorInfo(MonitorFromWindow(h,
                                MONITOR_DEFAULTTONEAREST), &mi)) {
                            p->rgrc[0].left   = mi.rcWork.left;
                            p->rgrc[0].top    = mi.rcWork.top;
                            p->rgrc[0].right  = mi.rcWork.right;
                            p->rgrc[0].bottom = mi.rcWork.bottom;
                            return 0;
                        }
                    }
                    return 0;
                }
                if (mode == SQLO_WIN_NC_NARROW) {
                NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)l;
                if (p) {
                    RECT* r = &p->rgrc[0];
                    LRESULT d = DefWindowProcW(h, msg, w, l);
                    int side = r->left;   /* the side ring the top matches */
                    if (r->top > side && side > 0) {
                        r->top = side;    /* the top ring comes down to it */
                        return 0;
                    }
                    return d;             /* the shell's own answer stands */
                }
                }
            }
            break;
        }
        case WM_MOVE:
        case WM_SIZE: {
            /* The maximise capture: the shell maximises by more than one road
               (a caption double-click, Win+Up, the taskbar, the strip's own
               button), and the rect restore goes back to is the window's last
               non-maximised rect - the one tracked below, not the maximised
               bounds the window measures by now. The frame comes off, so the
               rect remembered is the surface's, the units window.ini speaks. */
            if (msg == WM_SIZE && HIWORD(w) == SIZE_MAXIMIZED && !gMax &&
                gWinNormalHave) {
                gDragRect.x = gWinNormal.x;
                gDragRect.y = gWinNormal.y;
                gDragRect.w = gWinNormal.w - gWinFrameW;
                gDragRect.h = gWinNormal.h - gWinFrameH;
            }
            /* the tracked rect: every move and size while the window is
               neither minimised (the iconic rect is not a rect) nor zoomed
               (the maximised bounds are not the rect restore wants). This is
               also what keeps the rect fresh across shell-driven moves and
               resizes - the roads the manual loop never sees. */
            if (!IsIconic(h) && !IsZoomed(h)) {
                RECT r;
                if (GetWindowRect(h, &r)) {
                    gWinNormal.x = r.left; gWinNormal.y = r.top;
                    gWinNormal.w = r.right - r.left; gWinNormal.h = r.bottom - r.top;
                    gWinNormalHave = 1;
                }
            }
            break;
        }
        case WM_GETMINMAXINFO: {
            /* The floors the manual loop's tick held (follow_window's own
               400x300, in the surface's logical units), in the shell's own
               language: a shell-driven resize answers this message before it
               moves an edge, so the window cannot be run through the floors
               the layout would clamp against. The window is the surface plus
               the frame the narrow block measured around it; ptMinTrackSize is
               the window's outer size. */
            MINMAXINFO* mmi = (MINMAXINFO*)l;
            mmi->ptMinTrackSize.x = dev_px(400) + gWinFrameW;
            mmi->ptMinTrackSize.y = dev_px(300) + gWinFrameH;
            break;
        }
        case WM_NCPAINT: {
            /* The custom frame wears no non-client ring: the client IS the whole
               window, so there is nothing for this message to colour, and the
               one pixel of the shell's frame at the top is DWM's to composite.
               The delegate answers - it paints nothing - and no band, black or
               otherwise, is ever drawn under the custom frame. */
            if (sqlo_win_nc_mode() == SQLO_WIN_NC_CUSTOM) break;
            /* The ring's colour, argued above: the frame ring the style asks
               for is a strip of non-client the program never painted - RGFW's
               class brush is black and neither proc answered this message - so
               every exposure filled it with night. The paint takes the live
               palette's paper, read at message time like the erase case, and
               takes the whole ring: a lit band over black sides would be a
               worse lie than the one it replaces. The ring itself is the
               shell's computation - narrowed on top by the WM_NCCALCSIZE case,
               this is what colours whatever ring remains - so the resize and
               move geometry stays the shell's, frame-invariant under resize.
               The region is the message's when the
               shell sent one (the ring's exposed share) and the window's own
               ring minus the client when the message asks for everything; a
               region built here is deleted here, the shell's is not. */
            HRGN rgn = (HRGN)w;
            int own = 0;
            if (!rgn || rgn == (HRGN)1) {
                RECT wr, cr;
                POINT o;
                if (!GetWindowRect(h, &wr) || !GetClientRect(h, &cr)) break;
                o.x = 0; o.y = 0;
                ClientToScreen(h, &o);
                rgn = CreateRectRgnIndirect(&wr);
                {   /* the client's screen rect, cut out of the ring */
                    RECT cli = { o.x, o.y, o.x + cr.right, o.y + cr.bottom };
                    HRGN cr2 = CreateRectRgnIndirect(&cli);
                    if (cr2) { CombineRgn(rgn, rgn, cr2, RGN_DIFF); DeleteObject(cr2); }
                }
                own = 1;
            }
            if (rgn) {
                HDC dc = GetWindowDC(h);
                HBRUSH br = dc ? CreateSolidBrush(RGB(th_bg.r, th_bg.g, th_bg.b)) : NULL;
                if (dc && br) FillRgn(dc, rgn, br);
                if (br) DeleteObject(br);
                if (dc) ReleaseDC(h, dc);
            }
            if (own) DeleteObject(rgn);
            return 0;
        }
        case WM_ERASEBKGND: {
            /* The erase of an exposed client, argued above: the class brush
               RGFW registers is black, and the delegate would answer with it -
               a black band over the light theme. The erase takes the live
               palette's background instead, read at message time so a runtime
               theme switch erases with the scheme it switched to. The update
               rect is the region the message was sent for; an empty one leaves
               nothing to erase and the answer stands. */
            HDC dc = (HDC)w;
            RECT r;
            if (!GetUpdateRect(h, &r, FALSE)) return 1;
            HBRUSH br = CreateSolidBrush(RGB(th_bg.r, th_bg.g, th_bg.b));
            if (br) {
                FillRect(dc, &r, br);
                DeleteObject(br);
                return 1;
            }
            break;   /* no brush: the delegate's answer, black and all, is the
                        best left */
        }
        case WM_EXITSIZEMOVE: {
            /* the zoomed flag is local and the frame loop has been blocked
               inside the modal loop: re-read it here, or a window the shell
               restored mid-drag would still be written as maximised */
            int z = IsZoomed(h) ? 1 : 0;
            if (z != gMax) { gMax = z; A.maximized = z; }
            A.dirty = 1;   /* the settled size is a picture */
            win_geom_save();
            break;
        }
        case WM_DPICHANGED: {
            /* The display under the window changed its count of a pixel (a
               different-DPI monitor, a scaling change). The delegate below
               answers it - RGFW queues the scale event and DefWindowProc takes
               the shell's suggested rect - and the loop re-bakes the glyphs and
               re-sizes the window off that event. What this case adds is the
               belt: the whole client is invalidated, so every strip the change
               exposes is erased with the live palette's paper (the erase case
               above) and repainted by the next frame, and none of it is left
               showing the old picture or the class brush's black. The field
               report of a dark band over the light theme on a real GPU could
               not be reproduced on the WARP box at 100% scaling, so the whole
               client is answered here rather than only the region the shell
               happens to mark. */
            A.dirty = 1;
            InvalidateRect(h, NULL, FALSE);
            break;
        }
        default: break;
    }
    return CallWindowProcW(gRgfwProc, h, msg, w, l);
}

/* The native route from the UI's side: a press the hit test left to the UI
   (the two disagree only when the state changed between them) is handed to the
   window system as the non-client message that starts its loop, carrying the
   cursor's screen position in lParam as a real one does. DefWindowProc runs
   the move or size loop on it - the same loop a real caption or frame press
   runs, and the one the shell watches. */
static void sqlo_native_drag(int op, int arg) {
    HWND h = gWin->src.window;
    POINT p; p.x = 0; p.y = 0;
    if (!GetCursorPos(&p)) return;   /* no pointer, no loop */
    WPARAM code = (op == UI_WIN_DRAG) ? (WPARAM)HTCAPTION
                                      : (WPARAM)sqlo_zone_ht(arg);
    if (!code) return;
    PostMessage(h, WM_NCLBUTTONDOWN, code, MAKELPARAM(p.x, p.y));
}
#endif /* _WIN32 */

static void win_hook(int op, int arg) {
#ifdef _WIN32
    switch (op) {
        case UI_WIN_MIN:  ShowWindow(gWin->src.window, SW_MINIMIZE); break;
        case UI_WIN_MAX:  ShowWindow(gWin->src.window, gMax ? SW_RESTORE : SW_MAXIMIZE);
                          break;
        case UI_WIN_CLOSE: PostMessage(gWin->src.window, WM_CLOSE, 0, 0); break;
        case UI_WIN_DRAG:
        case UI_WIN_RESIZE:
            /* The native route is this platform's road (argued in the block
               above): the press becomes the non-client message that starts the
               shell's own move or size loop, and the loop - not this program -
               rides the pointer. SQLO_WIN_DRAG=manual falls through to the
               manual latch below, the field fallback. */
            if (!sqlo_win_drag_manual()) { sqlo_native_drag(op, arg); return; }
            break;
        default: break;
    }
#elif defined(__APPLE__)
    /* macOS: the window carries the native title bar (created without
       RGFW_windowNoBorder, see the window-creation flags below), so the
       window system itself owns move and resize - the manual pointer loop
       below is never run here, and a press on the strip's drag field or an
       edge band is left to the title bar. Custom-chrome drag and resize would
       need an NSEvent drag loop; that is a follow-up. What the strip's own
       buttons ask for is answered here. */
    switch (op) {
        case UI_WIN_MIN:
            RGFW_window_minimize(gWin);
            break;
        case UI_WIN_MAX:
            if (!gMax) {
                /* remember the rect the window had: restore goes back to it, the
                   way a decorated window's does */
                RGFW_window_getPosition(gWin, &gDragRect.x, &gDragRect.y);
                RGFW_window_getSize(gWin, &gDragRect.w, &gDragRect.h);
                RGFW_window_maximize(gWin);
            } else {
                /* there is no RGFW unmaximize API: the rect saved above, moved
                   and resized back to */
                RGFW_window_move(gWin, gDragRect.x, gDragRect.y);
                RGFW_window_resize(gWin, gDragRect.w, gDragRect.h);
            }
            break;
        case UI_WIN_CLOSE:
            gQuit = 1;   /* the loop asks the unsaved question, as the WM's close does */
            break;
        case UI_WIN_DRAG:
        case UI_WIN_RESIZE:
            return;   /* the native title bar moves and resizes the window */
        default: break;
    }
#else
    Display* dpy = (Display*)RGFW_getDisplay_X11();
    switch (op) {
        case UI_WIN_MIN:
            XIconifyWindow(dpy, gWin->src.window, DefaultScreen(dpy));
            break;
        case UI_WIN_MAX:
            if (!gMax) {
                /* remember the rect the window had: restore goes back to it, the
                   way a decorated window's does */
                RGFW_window_getPosition(gWin, &gDragRect.x, &gDragRect.y);
                RGFW_window_getSize(gWin, &gDragRect.w, &gDragRect.h);
                gRestorePend = 0;
                RGFW_window_maximize(gWin);
            } else {
                /* The state goes, and the geometry follows one frame after the
                   WM answers it (follow_window); resizing here would race the
                   state change and the WM would snap back over it. */
                if (getenv("SQLO_CLICKDBG")) fprintf(stderr, "max: restore asked, gMax=%d pend=%d rect=%d,%d %dx%d\n", gMax, gRestorePend, gDragRect.x, gDragRect.y, gDragRect.w, gDragRect.h);
                RGFW_toggleXMaximized(gWin, 0);
                gRestorePend = 1;
            }
            break;
        case UI_WIN_RESIZE:
            /* a maximized window is the window manager's to size: a resize
               drag here is a request the WM answers by refusing, and the drag
               would fight it; the maximize button un-maximizes first */
            if (gMax) return;
            break;
        case UI_WIN_CLOSE:
            gQuit = 1;   /* the loop asks the unsaved question, as the WM's close does */
            break;
        default: break;
    }
#endif
    /* The manual loop: latch the window's rect and the pointer's screen
       position, capture the pointer, and let win_drag_tick ride it until the
       button comes up. The zone arrives as arg; a move carries none.

       This is X11's road for drag and resize - the window manager there has no
       move loop of its own to join, and the pointer's own events are the only
       handle there is. On Win32 it is the field fallback SQLO_WIN_DRAG=manual
       restores (win_hook returns before reaching here on the native route);
       it is kept, not deleted, because a machine that proves the native route
       unavailable has this road to fall back on.

       The capture is NOT one call on both platforms, because the two
       platforms' "capture" are different animals. X11: XGrabPointer, which
       routes the pointer's events to the window and leaves the pointer itself
       free - the drag rides a true position. Win32: RGFW_window_captureMouse
       is ClipCursor, which pins the cursor to the window's client rect and
       RGFW re-pins it on every WM_MOVE and WM_SIZE. During a drag this app
       drives with its own SetWindowPos that is a feedback loop: the tick's
       delta comes from GetCursorPos, the cursor is held inside the window by
       the clip, and the window only grows as far as the clip lets the cursor
       lead it - the edge creeps at the clip boundary's pace (the ~1 px crawl) or stalls outright, and the drag never tracks
       the pointer 1:1. So on Win32 the capture is SetCapture - real message
       capture, the same one RGFW's WM_LBUTTONDOWN already holds for the press
       that precedes this - which routes every mouse message to the window and
       confines nothing; the cursor rides the pointer freely and the tick's
       delta is the pointer's true distance from the anchor. Re-asking is free
       and covers a press that arrived without RGFW's own SetCapture. */
    if (op == UI_WIN_DRAG || op == UI_WIN_RESIZE) {
        gDrag = (op == UI_WIN_DRAG) ? 1 : 2 + arg;
        RGFW_window_getPosition(gWin, &gDragRect.x, &gDragRect.y);
        RGFW_window_getSize(gWin, &gDragRect.w, &gDragRect.h);
        win_pointer(&gDragPx, &gDragPy);
        if (getenv("SQLO_RESIZE_DEBUG")) fprintf(stderr, "drag: latch op=%d arg=%d rect=%d,%d %dx%d ptr=%d,%d\n", op, arg, gDragRect.x, gDragRect.y, gDragRect.w, gDragRect.h, gDragPx, gDragPy);
        A.winDrag = gDrag;
#ifdef _WIN32
        SetCapture(gWin->src.window);
#elif defined(__APPLE__)
        /* macOS never latches: the native title bar owns move and resize, so
           win_hook returns before the manual loop and nothing is grabbed. */
#else
        /* RGFW_window_captureMouse is not this loop's capture: its X11 grab
           confines the pointer to the window (XGrabPointer's confineTo is the
           window), so an edge being dragged can never lead the window it
           resizes - the pointer pins to the current edge and the grow turns
           into a 1 px crawl, the same feedback loop ClipCursor makes on Win32.
           The grab this loop needs routes events and confines nothing. */
        XGrabPointer((Display*)RGFW_getDisplay_X11(), gWin->src.window, True,
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
#endif
    }
}

/* The manual loop: the pointer's own events are the handle. Screen coordinates,
   not window ones - the window moves under the pointer, so window coordinates
   would feed the window's own motion back as pointer motion and the drag would
   run away. X11's road for drag and resize, and Win32's SQLO_WIN_DRAG=manual
   fallback; on Win32's live native route the shell's own loop rides the
   pointer and this is never entered (win_hook returns before the latch). */
static void win_drag_end(void);

/* The work area of the monitor a point is on: a resize request beyond it is a
   request the WM answers by refusing or by animating the refusal - the crawl a
   grow-turns-into. Clamping every request inside what the screen grants keeps
   the edge riding the pointer 1:1 in both directions. */
static void workarea_at(int px, int py, int* wx, int* wy, int* ww, int* wh) {
    RGFW_monitor* mons[8];
    size_t n = 0;
    for (int i = 0; i < 8; i++) mons[i] = NULL;
    *wx = 0; *wy = 0; *ww = 0; *wh = 0;
    if (!RGFW_getMonitorsPtr(8, mons, &n) || n == 0) return;
    RGFW_monitor* pick = NULL;
    for (size_t i = 0; i < n && !pick; i++) {
        int mx, my, mw, mh;
        if (!RGFW_monitor_getWorkarea(mons[i], &mx, &my, &mw, &mh) || mw <= 0 || mh <= 0) continue;
        if (px >= mx && px < mx + mw && py >= my && py < my + mh) pick = mons[i];
    }
    if (!pick) pick = RGFW_getPrimaryMonitor();
    if (!pick && n > 0) pick = mons[0];
    if (!pick) return;
    int mx, my, mw, mh;
    if (!RGFW_monitor_getWorkarea(pick, &mx, &my, &mw, &mh) || mw <= 0 || mh <= 0) return;
    *wx = mx; *wy = my; *ww = mw; *wh = mh;
}

static void win_drag_tick(void) {
#ifdef _WIN32
    /* The release event ends the drag; this is the belt to that suspenders. A
       release that never arrives - a capture lost mid-drag, a message the pump
       swallowed - would otherwise leave the window latched to a pointer that
       is no longer pressing, and nothing but the next press would clear it. */
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) { win_drag_end(); return; }
#endif
    int rx = gDragPx, ry = gDragPy;   /* a failed query moves nothing */
    win_pointer(&rx, &ry);
    int dx = rx - gDragPx, dy = ry - gDragPy;
    if (getenv("SQLO_RESIZE_DEBUG") && (dx || dy)) fprintf(stderr, "drag: tick ptr=%d,%d dx=%d dy=%d gDrag=%d\n", rx, ry, dx, dy, gDrag);
    if (gDrag == 1) {
        RGFW_window_move(gWin, gDragRect.x + dx, gDragRect.y + dy);
    } else {
        int x = gDragRect.x, y = gDragRect.y, w = gDragRect.w, h = gDragRect.h;
        int z = gDrag - 2;
        switch (z) {
            case UI_WINZONE_N:  y += dy; h -= dy; break;
            case UI_WINZONE_S:  h += dy; break;
            case UI_WINZONE_W:  x += dx; w -= dx; break;
            case UI_WINZONE_E:  w += dx; break;
            case UI_WINZONE_NW: x += dx; y += dy; w -= dx; h -= dy; break;
            case UI_WINZONE_NE: y += dy; w += dx; h -= dy; break;
            case UI_WINZONE_SW: x += dx; h += dy; w -= dx; break;
            case UI_WINZONE_SE: w += dx; h += dy; break;
            default: break;
        }
        /* the floors follow_window would enforce anyway, held here so a resize
           cannot run the window through them and snap back */
        if (w < 400) {
            if (z == UI_WINZONE_W || z == UI_WINZONE_NW || z == UI_WINZONE_SW) x -= 400 - w;
            w = 400;
        }
        if (h < 300) {
            if (z == UI_WINZONE_N || z == UI_WINZONE_NW || z == UI_WINZONE_NE) y -= 300 - h;
            h = 300;
        }
        /* the request stays inside the screen's work area: past it the WM
           refuses or animates the refusal, which is the slow-grow crawl */
        int wx, wy, ww, wh;
        workarea_at(gDragRect.x, gDragRect.y, &wx, &wy, &ww, &wh);
        if (ww > 0 && wh > 0) {
            if (w > ww) w = ww;
            if (h > wh) h = wh;
            if (x + w > wx + ww) x = wx + ww - w;
            if (y + h > wy + wh) y = wy + wh - h;
            if (x < wx) x = wx;
            if (y < wy) y = wy;
        }
        RGFW_window_move(gWin, x, y);
        /* the sizes above are the surface's (the floors and the latched rect
           are too); the window is the surface plus the frame the narrow block
           measured (zero on X11), so the edge rides the pointer 1:1 */
        RGFW_window_resize(gWin, w + gWinFrameW, h + gWinFrameH);
    }
    A.dirty = 1;   /* a window under the pointer is a picture in motion */
}

static void win_drag_end(void) {
    if (!gDrag) return;
    gDrag = 0;
    A.winDrag = 0;
#ifdef _WIN32
    /* the belt to RGFW's own WM_LBUTTONUP release: whichever gets there first,
       the capture is gone and no clip is ever set, so nothing to un-clip. */
    ReleaseCapture();
#elif defined(__APPLE__)
    /* nothing was grabbed (macOS never latches the manual loop) */
#else
    XUngrabPointer((Display*)RGFW_getDisplay_X11(), CurrentTime);
#endif
    A.dirty = 1;
    /* the button is up: the drag's answer is final, and it goes to the file */
    win_geom_save();
}

/* ------------------------------------------------------------ clipboard -- */
char* sqlo_clip_paste(void) {
    const RGFW_dataTransfer* d = RGFW_readClipboard(RGFW_dataText);
    if (!d || !d->data) return NULL;
    return ng_strdup(d->data);
}
void sqlo_clip_copy(const char* text) {
    RGFW_dataTransfer dt;
    dt.data = text;
    dt.length = strlen(text) + 1;
    dt.type = RGFW_dataText;
    if (!RGFW_writeClipboard(&dt)) fprintf(stderr, "SQLon: the clipboard rejected the text\n");
}

/* --------------------------------------------------------------- input --- */
static int ui_key_of(RGFW_key k) {
    switch (k) {
        case RGFW_keyEscape:    return UI_KEY_ESC;
        case RGFW_keyBackSpace: return UI_KEY_BACKSPACE;
        case RGFW_keyDelete:    return UI_KEY_DELETE;
        case RGFW_keyEnter:     return UI_KEY_ENTER;
        case RGFW_keyTab:       return UI_KEY_TAB;
        case RGFW_keySpace:     return UI_KEY_SPACE;
        case RGFW_keyLeft:      return UI_KEY_LEFT;
        case RGFW_keyRight:     return UI_KEY_RIGHT;
        case RGFW_keyUp:        return UI_KEY_UP;
        case RGFW_keyDown:      return UI_KEY_DOWN;
        case RGFW_keyHome:      return UI_KEY_HOME;
        case RGFW_keyEnd:       return UI_KEY_END;
        case RGFW_keyPageUp:    return UI_KEY_PGUP;
        case RGFW_keyPageDown:  return UI_KEY_PGDN;
        case RGFW_keyInsert:    return UI_KEY_INS;
        case RGFW_keyPadPlus:   return UI_KEY_PAD_PLUS;
        case RGFW_keyPadMinus:  return UI_KEY_PAD_MINUS;
        case RGFW_keyPad0:      return UI_KEY_PAD_0;
        /* The modifiers have to arrive as keys in their own right. Their release is
           the only point at which the app is told the user let go of them, and the
           mask that arrives with the release still lists the one being released. */
        case RGFW_keyShiftL: case RGFW_keyShiftR:     return UI_KEY_SHIFT;
        case RGFW_keyControlL: case RGFW_keyControlR: return UI_KEY_CTRL;
        case RGFW_keyAltL: case RGFW_keyAltR:         return UI_KEY_ALT;
        case RGFW_keyF1:        return UI_KEY_F1;
        case RGFW_keyF2:        return UI_KEY_F2;
        case RGFW_keyF3:        return UI_KEY_F3;
        case RGFW_keyF4:        return UI_KEY_F4;
        case RGFW_keyF5:        return UI_KEY_F5;
        case RGFW_keyF6:        return UI_KEY_F6;
        default:
            if (k >= 'a' && k <= 'z') return UI_KEY_LETTER((int)k);
            if (k >= 'A' && k <= 'Z') return UI_KEY_LETTER((int)k + 32);
            /* RGFW names a printable key by the character it types, so the digits,
               '-' and '=' arrive as themselves and a shortcut can be spelled with
               them instead of inventing a code. Space is handled above, as
               UI_KEY_SPACE. Typing a character is still a separate event
               (RGFW_keyChar), so this only says which key was pressed. */
            if (k > ' ' && k <= '~') return UI_KEY_CHAR((int)k);
            return UI_KEY_NONE;
    }
}
static int ui_mods_of(RGFW_keymod m) {
    int r = 0;
    if (m & RGFW_modShift)   r |= UI_SHIFT;
    if (m & RGFW_modControl) r |= UI_CTRL;
    if (m & RGFW_modAlt)     r |= UI_ALT;
    return r;
}

/* Does the gate file exist yet? Opening it is the portable answer, and this is a
   test hook rather than a path a person types: it is written by the test driver in
   the same folder it writes the pictures to, so it is ASCII by construction. */
static int gateWritten(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* write a rectangle of the frame rather than the whole window. The X11 input
   test compares two runs that differ only by a click, and the rest of the frame
   contains a caret that blinks on the wall clock, so the whole image is not
   comparable between runs. */
static int shot_crop(sqlo_host* h, const char* path, int x, int y, int w, int hh) {
    /* the host does the readback, the crop and the write: it is the only place
       that knows how a PNG gets opened on this platform */
    return sqlo_host_shot_rect(h, path, x, y, w, hh);
}

int main(int argc, char** argv) {
    int W = NG_DEFAULT_W, Hh = NG_DEFAULT_H;
    long maxFrames = -1;
    const char* shotPath = NULL;
    const char* waitPath = NULL;      /* --wait-for FILE: shoot when the driver says */
    const char* dbFile = NULL;
    int crop[4] = { 0, 0, 0, 0 };     /* --crop x y w h: save only this region */
    int sizeAsked = 0;                /* --width/--height named a size on the line */

#if defined(_WIN32)
    /* Console policy: "a console only when one is already there". Both Windows
       links carry -mwindows, so the exe is GUI-subsystem and Windows never
       creates a console for it. Launched from a console (cmd, PowerShell, a
       terminal), the child inherits that console and GetConsoleWindow() says
       so; stderr then belongs to the caller's terminal and every diagnostic
       below lands where the person who ran the command can read it. Launched
       from Explorer or a shortcut there is no console: stderr has no valid
       handle, and this points it at NUL so every write is a cheap, explicit
       no-op instead of a write to whatever handle happened to be inherited.
       Diagnostics do not go missing either way - ng_dx11_log (and the exit
       messages) also append to sqlodbg.log beside the exe. Neither
       AllocConsole nor AttachConsole is ever called: creating a console here
       is exactly the startup flash this guard exists to prevent. */
    if (!GetConsoleWindow()) freopen("NUL", "w", stderr);
#endif

    /* The arguments are read as UTF-8 before anything looks at them. On Windows
       the C runtime hands main() the ANSI code page, while every path this
       program touches is opened as UTF-16 - so `sqlon café.sql` arrives as
       bytes naming a different file, or none, by the time they reach the file
       layer. Everywhere else this is the argv the shell passed. */
    static char store[SQLO_ARGV_MAX][NG_PATH_MAX];
    char* av[SQLO_ARGV_MAX];
    int n8 = sqlo_host_argv(argc, argv, store, av, SQLO_ARGV_MAX);
    if (n8 < 0) {
        fprintf(stderr, "SQLon: the command line is longer than this program can hold\n");
        return 4;
    }
    argc = n8; argv = av;

    /* An argument that is not an option is a file to open, in the order given:
       `sqlon orders.sql` starts with orders.sql in front of you, and
       `sqlon a.sql b.sql` starts with both, the last one active. */
    static char file[SQLO_ARGV_MAX][NG_PATH_MAX];
    int nFile = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--width")  && i + 1 < argc) { W = atoi(argv[++i]); sizeAsked = 1; }
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) { Hh = atoi(argv[++i]); sizeAsked = 1; }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--shot")   && i + 1 < argc) shotPath = argv[++i];
        else if (!strcmp(argv[i], "--wait-for") && i + 1 < argc) waitPath = argv[++i];
        else if (!strcmp(argv[i], "--crop")   && i + 3 < argc) {
            crop[0] = atoi(argv[++i]); crop[1] = atoi(argv[++i]);
            crop[2] = atoi(argv[++i]); crop[3] = atoi(argv[++i]);
        }
        else if (!strcmp(argv[i], "--db")     && i + 1 < argc) dbFile = argv[++i];
        else if (argv[i][0] != '-' && nFile < SQLO_ARGV_MAX)
            snprintf(file[nFile++], NG_PATH_MAX, "%s", argv[i]);
        else {
            fprintf(stderr, "usage: %s [--width W] [--height H] [--db FILE]"
                            " [--frames N] [--shot FILE.png] [--crop X Y W H]"
                            " [--wait-for FILE] [FILE...]\n", argv[0]);
            return 4;
        }
    }
    if (W < 640) W = 640;
    if (Hh < 480) Hh = 480;

#ifdef _WIN32
    /* The taskbar's identity for this process, asked for before any window
       exists: one string the shell resolves the taskbar button, the grouping
       and the thumbnails to, wherever the exe was downloaded to. Without it
       the identity is the exe's own path - the same program run from two
       folders is two taskbar identities, and a button whose identity moved is
       a button that misbehaves on Windows 11. The style fix at the window is
       what makes the button toggle; this is what makes it the button of one
       app. Best-effort: a refusal here leaves the default identity in place,
       which is the answer every legacy Win32 app runs on. */
    SetCurrentProcessExplicitAppUserModelID(L"SQLon");
#endif

    if (RGFW_init(NG_APP_NAME,
#if defined(_WIN32) && !defined(SQLO_GPU_D3D11)
                  RGFW_initOpenGL
#elif defined(_WIN32)
                  0
#elif defined(__APPLE__)
                  RGFW_initOpenGL
#else
                  RGFW_initEGL
#endif
                  ) < 0) {
        fprintf(stderr, "SQLon: could not initialise the window system\n");
        return 1;
    }
#ifndef SQLO_GPU_D3D11
    RGFW_glHints* hints = RGFW_getGlobalHints_OpenGL();
    hints->major = NG_GL_VERSION_MAJOR;
    hints->minor = NG_GL_VERSION_MINOR;
    hints->profile = RGFW_glCore;
    hints->samples = 4;
    RGFW_setGlobalHints_OpenGL(hints);
#endif

    /* the primary monitor is the only one the window can be on before it exists.
       once it does exist, the monitor it actually landed on gets the last word. */
    gScale = monitor_scale_of(RGFW_getPrimaryMonitor());
    A.scale = gScale;   /* the ui's grab bands are surface pixels; see sqlo_app */

    /* The remembered window: position, size and the two splitter positions,
       read before anything asks the window system for a size. The record is
       the one window.ini in the config directory holds (dat_config_file -
       the same folder connections.ini answers to); a missing, unreadable or
       half-remembered file is silent, and today's defaults answer for it.
       --width/--height on the command line outrank the remembered rect: a
       size asked for is a size asked for. The splits apply either way -
       they belong to the window, not to the ask. */
    ui_winrec winRec;
    memset(&winRec, 0, sizeof winRec);
    dat_config_file(gWinFile, (int)sizeof gWinFile, "window.ini");
    if (gWinFile[0]) {
        char why[NG_MSG_MAX] = "";
        ui_win_load(gWinFile, &winRec, why, (int)sizeof why);
    }

    /* Ask for the centred position up front: RGFW_createWindow shows the window
       immediately, so centre-after-create flashed the default corner first and
       then jumped. place_window below still runs for the maximise case. */
    int startX = 60, startY = 60, startMax = 0;
    int restored = 0;
    if (!sizeAsked && winRec.haveRect) {
        /* the remembered rect, clamped into the work area of the monitor it
           was on (the primary's when that monitor is gone): what survives is
           a window fully on screen, at a size ui_resize will draw at */
        int wlx = 0, wly = 0, wlw = 0, wlh = 0;
        restore_workarea(winRec.x, winRec.y, &wlx, &wly, &wlw, &wlh);
        if (wlw > 0 && wlh > 0 && ui_win_clamp(&winRec, wlx, wly, wlw, wlh) == 0) {
            W = winRec.w; Hh = winRec.h;
            startX = dev_px(winRec.x); startY = dev_px(winRec.y);
            restored = 1;
        }
    }
    if (!restored) placement_for(dev_px(W), dev_px(Hh), &startX, &startY, &startMax);
    /* no frame of the window system's own: the chrome strip in the surface is
       the titlebar, the menus and the window buttons (Win32 WS_POPUP without
       WS_CAPTION; X11 _MOTIF_WM_HINTS decorations off). macOS is the
       exception: the window keeps the native title bar - it owns move and
       resize - and the manual drag loop stays out (argued at win_hook). */
    gWin = RGFW_createWindow(NG_APP_NAME, startX, startY, dev_px(W), dev_px(Hh),
#if defined(_WIN32) && !defined(SQLO_GPU_D3D11)
                             RGFW_windowOpenGL | RGFW_windowNoBorder
#elif defined(_WIN32)
                             RGFW_windowNoBorder
#elif defined(__APPLE__)
                             RGFW_windowOpenGL
#else
                             RGFW_windowEGL | RGFW_windowNoBorder
#endif
                             );
    if (!gWin) {
#ifdef SQLO_GPU_D3D11
        fprintf(stderr, "SQLon: window creation failed\n");
#else
        fprintf(stderr, "SQLon: window creation failed (OpenGL %d.%d core?)\n",
                NG_GL_VERSION_MAJOR, NG_GL_VERSION_MINOR);
#endif
        RGFW_deinit();
        return 1;
    }
#ifdef _WIN32
    /* Window semantics for the shell, before anything else touches the window.
       RGFW makes a borderless window WS_POPUP | WS_SYSMENU: a popup, not an
       application window. The taskbar shows a button for it (WS_EX_APPWINDOW)
       but the shell files it away as fixed and not-an-app - the button does not
       toggle minimize/restore, and Win+arrows and the snap layouts pass it by:
       the "fixed property window". WM_SYSCOMMAND was never
       the problem - RGFW's wndproc falls through to DefWindowProc for it, so
       SC_MINIMIZE/SC_RESTORE/SC_MAXIMIZE are answered the moment they arrive -
       the style is: a popup with no minimize box, no maximize box and no sizing
       frame is not a window the shell will minimize, maximize or snap.

       The look does not move: the chrome is still drawn in the surface, no
       system caption. What changes is the style every custom-chrome window
       wears - an overlapped window with the three shell buttons and the sizing
       frame - so the shell treats it like any other app window. The sizing
       frame is the one thing the new style asks for that the surface does not
       draw, so the window is grown by exactly the frame the new style adds over
       the old (AdjustWindowRectEx, measured both ways) and the client area -
       the surface - keeps the size it was asked for. gWinFrameW/H carry that
       frame to the three places that turn an asked-for size into a window size,
       so the surface keeps riding the pointer and window.ini keeps remembering
       the surface, not the frame. X11 never reaches here and its frame stays
       zero. */
    {
        HWND hwnd = gWin->src.window;
        RECT cl = { 0, 0, 0, 0 };
        RECT rOld = { 0, 0, 0, 0 }, rNew = { 0, 0, 0, 0 };
        DWORD oldStyle, oldEx, newStyle, newEx;
        GetClientRect(hwnd, &cl);
        rOld.right = rNew.right = cl.right;
        rOld.bottom = rNew.bottom = cl.bottom;
        oldStyle = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
        oldEx = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        /* WS_POPUP out, the overlapped family in (WS_OVERLAPPED is the zero
           type the family hangs from); the shell buttons and the sizing frame
           on; APPWINDOW kept and TOOLWINDOW kept out - the button that toggles
           is the button of an app window, not a tool's. */
        newStyle = (oldStyle & ~(DWORD)WS_POPUP) | (DWORD)(WS_OVERLAPPED | WS_SYSMENU
                   | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME);
        newEx = (oldEx | (DWORD)WS_EX_APPWINDOW) & ~(DWORD)WS_EX_TOOLWINDOW;
        AdjustWindowRectEx(&rOld, oldStyle, FALSE, oldEx);
        AdjustWindowRectEx(&rNew, newStyle, FALSE, newEx);
        gWinFrameW = (rNew.right - rNew.left) - (rOld.right - rOld.left);
        gWinFrameH = (rNew.bottom - rNew.top) - (rOld.bottom - rOld.top);
        SetWindowLongPtrW(hwnd, GWL_STYLE, (LONG_PTR)newStyle);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, (LONG_PTR)newEx);
        if (sqlo_win_nc_mode() == SQLO_WIN_NC_CUSTOM) {
            /* the custom frame: the client IS the whole window, so there is no
               ring to grow clear of - the window keeps the size it was asked
               for, the frame the drag tick and the min track size would add is
               zero, and the subclass's WM_NCCALCSIZE answer makes the client
               the whole of it at the recomputation after the subclass stands. */
            gWinFrameW = gWinFrameH = 0;
        } else {
            /* the frame recomputed: the window grows by the frame, the top-left
               stays where the placement put it, and the client area inside keeps
               the size that was asked for. */
            SetWindowPos(hwnd, NULL, 0, 0, cl.right + gWinFrameW, cl.bottom + gWinFrameH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
    /* The subclass, installed once the style is final: WM_NCHITTEST answers
       the strip and the bands with the codes that put a press into the shell's
       own move/size loop, WM_SIZE remembers the rect restore goes back to, and
       WM_EXITSIZEMOVE writes window.ini where a shell-driven move or resize
       ends. RGFW's proc stays the delegate for everything else. See the
       hand-decorated-window block for the argument. */
    {
        HWND hwnd = gWin->src.window;
        WNDPROC prev = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC,
                                                  (LONG_PTR)sqlo_wndproc);
        if (prev) gRgfwProc = prev;
        /* Seed the tracked rect: the window is normal here by construction -
           the style fix just measured the frame around the surface - so the
           first maximise has a rect to capture even before any move or size
           event has arrived. */
        RECT r;
        if (GetWindowRect(hwnd, &r)) {
            gWinNormal.x = r.left; gWinNormal.y = r.top;
            gWinNormal.w = r.right - r.left; gWinNormal.h = r.bottom - r.top;
            gWinNormalHave = 1;
        }
    }
    /* The narrow applied to the window that is already up, argued at the
       subclass's WM_NCCALCSIZE case: the style's frame is the shell's, and on
       Windows 10/11 its top share is the deep band the narrow road thins
       (31 px against 8 px on Windows 11 24H2 at 100% scaling). The
       frame recomputation with the subclass standing brings the narrow into
       effect before any frame is drawn - measured on the non-composited VM
       session the set is not sent at creation at all, so this recomputation
       is what makes it take effect there - and the frame around the surface
       is then measured, the narrow's own answer not assumed: gWinFrameW/H end
       as the frame the window wears, which is what the three places that turn
       an asked-for size into a window size (the monitor-scale resize, the
       DPI-change resize, the drag tick) add. The window is then taken back
       down by exactly the narrowing: without the take-back the client would
       sit the narrowing taller than the surface asked for, and window.ini
       would remember a surface that grows a little at every start. The
       top-left stays where the placement put it, the sides and the bottom
       keep the shell's frame, and the client lands on exactly the pixels
       asked for. SQLO_WIN_NC=system leaves the whole block out: the frame
       stays as the style made it, the shell's own semantics. */
    if (sqlo_win_nc_mode() == SQLO_WIN_NC_NARROW) {
        HWND hwnd = gWin->src.window;
        RECT wr0, cr0;
        POINT o0;
        /* the frame the window wears before the narrow, measured */
        int frameH0 = -1;
        if (GetWindowRect(hwnd, &wr0) && GetClientRect(hwnd, &cr0)) {
            o0.x = 0; o0.y = 0;
            ClientToScreen(hwnd, &o0);
            frameH0 = (wr0.bottom - wr0.top) - cr0.bottom;
        }
        /* the recomputation: the subclass's WM_NCCALCSIZE answers here */
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
        /* the frame the window wears now, measured; and the take-back */
        RECT wr, cr;
        POINT o;
        if (GetWindowRect(hwnd, &wr) && GetClientRect(hwnd, &cr)) {
            o.x = 0; o.y = 0;
            ClientToScreen(hwnd, &o);
            gWinFrameW = (wr.right - wr.left) - cr.right;
            gWinFrameH = (wr.bottom - wr.top) - cr.bottom;
            if (frameH0 > 0 && frameH0 > gWinFrameH) {
                SetWindowPos(hwnd, NULL, 0, 0, wr.right - wr.left,
                             (wr.bottom - wr.top) - (frameH0 - gWinFrameH),
                             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        /* the tracked rect again: the SetWindowPos calls above moved the
           window, and the maximise capture reads this rect */
        RECT r2;
        if (GetWindowRect(hwnd, &r2)) {
            gWinNormal.x = r2.left; gWinNormal.y = r2.top;
            gWinNormal.w = r2.right - r2.left; gWinNormal.h = r2.bottom - r2.top;
            gWinNormalHave = 1;
        }
    }
    /* The custom frame put up: the recomputation with the subclass standing, so
       WM_NCCALCSIZE answers the whole window as the client and the style's frame
       never becomes a ring - the client IS the window - while the shell still
       sees an overlapped, resizable window for the rounding, the snap and the
       taskbar. The one pixel of the shell's frame extended into the client's top
       is the recipe's DWM edge: it keeps the Win11 rounding and the snap offers
       without the deep band. */
    if (sqlo_win_nc_mode() == SQLO_WIN_NC_CUSTOM) {
        HWND hwnd = gWin->src.window;
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
        MARGINS mg = { 0, 0, 1, 0 };
        DwmExtendFrameIntoClientArea(hwnd, &mg);
        /* the tracked rect: the recomputation above did not move the window, but
           the maximise capture reads this rect and the window is normal here */
        RECT r3;
        if (GetWindowRect(hwnd, &r3)) {
            gWinNormal.x = r3.left; gWinNormal.y = r3.top;
            gWinNormal.w = r3.right - r3.left; gWinNormal.h = r3.bottom - r3.top;
            gWinNormalHave = 1;
        }
    }
#ifndef SQLO_GPU_D3D11
    RGFW_window_makeCurrentContext_OpenGL(gWin);
#endif
    /* Window/taskbar icon, belt and suspenders. The named "RGFW_ICON" entry
       in res/resources.rc feeds RGFW's window-class icon (title bar, Alt-Tab);
       this sets the same icon per window so the taskbar button gets it even
       where the class icon alone would not propagate. RGFW's own
       RGFW_window_setIcon only takes raw pixel data, so the exe's embedded
       icon is loaded directly and pushed with WM_SETICON. */
    {
        HICON ico = (HICON)LoadImageA(GetModuleHandleA(NULL), "RGFW_ICON",
                                      IMAGE_ICON, 0, 0,
                                      LR_DEFAULTSIZE | LR_SHARED);
        if (!ico)
            ico = (HICON)LoadImageA(GetModuleHandleA(NULL),
                                    MAKEINTRESOURCEA(1), IMAGE_ICON, 0, 0,
                                    LR_DEFAULTSIZE | LR_SHARED);
        if (ico) {
            SendMessageA(gWin->src.window, WM_SETICON, ICON_SMALL, (LPARAM)ico);
            SendMessageA(gWin->src.window, WM_SETICON, ICON_BIG, (LPARAM)ico);
        }
    }
#elif defined(__APPLE__)
    RGFW_window_makeCurrentContext_OpenGL(gWin);
#else
    RGFW_window_makeCurrentContext_EGL(gWin);
#endif

    /* A text editor does not need 500 frames a second: it needs one frame when
       something changed. Without a swap interval the loop runs as fast as the card
       can be fed, the fan notices, and every frame is one the monitor was never
       ready to show. One is the monitor's own cadence - 60 Hz here, whatever it
       is there. SQLO_NO_VSYNC hands the throttle back to the driver, which is what
       a measurement of the frame itself wants. */
#ifndef SQLO_GPU_D3D11
    int vsync = getenv("SQLO_NO_VSYNC") == NULL;
/* Windows' GL path and macOS' Cocoa path are the same API: the native
   context's own swap interval. */
#if defined(_WIN32) || defined(__APPLE__)
    RGFW_window_swapInterval_OpenGL(gWin, vsync ? 1 : 0);
#else
    RGFW_window_swapInterval_EGL(gWin, vsync ? 1 : 0);
#endif
#else
    /* The D3D11 backend reads SQLO_NO_VSYNC itself and applies the interval
       to Present; there is no WGL swap interval to set. */
#endif

    char err[256] = "";
    /* the monitor the window is on may not be the one it was sized for - a second
       display with different scaling is exactly that. Re-read it, resize the window
       to what was asked for on THIS one, and bake the glyphs at this one's size. */
    float monScale = monitor_scale_of(RGFW_window_getMonitor(gWin));
    if (monScale != gScale) {
        gScale = monScale;
        A.scale = gScale;
        /* the size asked for is the surface's, and RGFW_window_resize is asked
           for the surface: on Win32 its resizePlatform answers the question by
           adding the frame itself (AdjustWindowRectEx over the asked rect), so
           the client lands on exactly the pixels asked for. Adding gWinFrame
           here as well - as an earlier revision did, reading the ask as the
           window's outer size - left the client one frame too big in each
           dimension after the display changed its count. X11 wears no frame
           (gWinFrame is zero there), so the ask is the window there either. */
        RGFW_window_resize(gWin, dev_px(W), dev_px(Hh));
    }
#if defined(_WIN32) && !defined(SQLO_GPU_D3D11)
    if (sqlo_host_init(&H, (ng_gl_getproc)RGFW_getProcAddress_OpenGL, err, (int)sizeof(err), gScale)) {
#elif defined(_WIN32)
    /* The D3D11 backend makes its own device; there is no GL loader to feed. */
    if (sqlo_host_init(&H, NULL, err, (int)sizeof(err), gScale)) {
#elif defined(__APPLE__)
    /* The Cocoa backend resolves every GL entry point out of the
       com.apple.opengl bundle, the same resolver the Windows GL path uses. */
    if (sqlo_host_init(&H, (ng_gl_getproc)RGFW_getProcAddress_OpenGL, err, (int)sizeof(err), gScale)) {
#else
    if (sqlo_host_init(&H, (ng_gl_getproc)eglGetProcAddress, err, (int)sizeof(err), gScale)) {
#endif
        fprintf(stderr, "SQLon: %s\n", err[0] ? err : "graphics init failed");
        return 2;
    }
    printf("SQLon on %s\n", H.renderer ? H.renderer : "an unknown renderer");
    if (gScale != 1.0f)
        printf("SQLon: %.2f device pixels per logical pixel - %dx%d pixels for a %dx%d window\n",
               (double)gScale, dev_px(W), dev_px(Hh), W, Hh);
#ifdef SQLO_GPU_D3D11
    /* The swapchain belongs to the window: attach it now that the window and
       the device both exist. Every later resize goes through the backend's
       target change (ResizeBuffers before the first draw of the new size),
       and every frame ends in ng_gpu_dx11_present below. */
    {
        int sw = 0, sh = 0;
        RGFW_window_getSize(gWin, &sw, &sh);
        ng_gpu_dx11_set_swapchain(&H.gpu, gWin->src.window, sw, sh);
    }
#endif


    ui_init(&A, &H.gpu, &H.txt, &H.spr, &H.logo, W, Hh);
    A.hudCpuRead = sqlo_process_cpu_ms;   /* the overlay's CPU percentage, measured */
    /* the remembered splitters, clamped by the contract that owns them:
       ui_resize holds the explorer's and results' floors and ceilings, and
       a resultsSet of 0 means the proportional default it derives */
    if (winRec.haveSplits) {
        A.explorerW = winRec.explorerW;
        A.resultsH = winRec.resultsH;
        A.resultsSet = winRec.resultsSet;
        ui_resize(&A, A.w, A.h);
    }
    /* hot exit: the unsaved folder is read back before the first frame, so a
       session that ended with work in it starts with that work in its tabs. */
    ui_bak_restore(&A);
    /* The one window to type in, made only if the restore brought nothing: a
       restored session starts with exactly the tabs it left with. */
    ui_tab_start(&A);
    /* the window wears no frame of its own: the chrome strip in the surface
       carries the title, the menus and the window buttons, and the host answers
       the pointer's bands at the edges and corners */
    A.showTitleBar = 1;
    A.winChrome = 1;
    sqlo_win_hook = win_hook;
    /* a remembered rect was asked for at creation and clamped to a work area
       it fits, so the centre-or-maximise placement has nothing left to do;
       running it anyway would move the window back to the centre */
    if (!restored) place_window(gWin, dev_px(W), dev_px(Hh));

    /* A connection named on the command line opens right away - like SSMS
       starting against the last server. One title for one connection, whatever
       started it: dat_conn_title is what the Connect dialog uses, and a
       connection started from a command line should not name itself differently
       in the tree. */
    if (dbFile) {
        dat_conninfo ci;
        dat_conninfo_default(&ci);
        snprintf(ci.file, sizeof(ci.file), "%s", dbFile);
        dat_conn_title(&ci, ci.title, (int)sizeof ci.title);
        char cerr[256] = "";
        int slot = ui_live_open(&A, &ci, cerr, (int)sizeof(cerr));
        if (slot >= 0) {
            ui_conn_take(&A, slot);
            ui_live_tree(&A, slot, ci.title);
            for (int i = 0; i < A.nTab; i++)
                if (A.tab[i].live == slot) sqlo_ed_set_dialect(&A.tab[i].ed, dat_db_dialect(&A.live[slot].db));
            /* The Tables node opens with the connection, the way every other
               connect path leaves it (ui_conn_landed): a connection named on the
               command line is a connection that worked, and the explorer shows
               what it was made for. The name on the line is a file, so no
               database was asked for and no tab follows - only the opening. */
            ui_conn_landed(&A, slot, ci.database);
            ui_msg_add(&A, "Connected.", 2);
        } else {
            ui_msg_add(&A, cerr, 1);
            A.bottomTab = 1;
        }
    } else {
        /* Nothing named on the command line: the saved connections (if any) are
           what the explorer already shows, and a person with none saved is shown
           the Connect form. There is no connection the program makes for itself. */
        ui_startup(&A);
    }

    /* Files open after the connection, because an editor colours a query for the
       dialect it runs against and a tab opened first would be coloured for the
       wrong one. A name that is not there, or is a folder, leaves the tab it was
       meant for alone: the reason goes into the Messages panel, the panel is
       brought forward so the reason is actually seen, and the console still
       starts - refusing to run because one name was mistyped is a worse answer
       than saying which name was wrong. */
    int badFile = 0;
    for (int i = 0; i < nFile; i++)
        if (ui_open_arg(&A, file[i], NULL, 0)) badFile = 1;
    if (badFile) A.bottomTab = 1;

    /* SQLO_KEYLOG prints every key event as the window system hands it over: the
       press of a key (with the flag the host sets when it is repeating a key it
       already has down) and the character that press produced. Those are two
       separate deliveries, and "the key does not repeat" can be either one
       missing - which is the whole of the diagnosis, and is not something a
       screenshot can say. SQLO_KEYLOG=1 writes to stderr; SQLO_KEYLOG=some/path
       writes to that file instead, because a double-clicked window on Windows
       has no stderr to write to. */
    /* SQLO_MOUSEDUMP prints each button event with the coordinates the UI will
       use and the modal panel as the last frame recorded it: a dialog that
       answers nothing to a click inside itself is a question about which rectangle
       the click was measured against, and on a desktop there is no `layout` to ask. */
    const int mouseDump = getenv("SQLO_MOUSEDUMP") != NULL;
    /* Diagnostic mirror for the "arrow over text after release" report: with
       SQLO_CURSORLOG set, one line per pointer motion goes to cursorlog.txt in
       the working directory - the cursor decision plus every state field the
       decision reads. Off by default, zero cost when unset. */
    FILE* curLog = getenv("SQLO_CURSORLOG") ? fopen("cursorlog.txt", "w") : NULL;
    const char* keyLogFile = getenv("SQLO_KEYLOG");
    FILE* keyOut = stderr;
    if (keyLogFile && *keyLogFile && strcmp(keyLogFile, "1")) {
        keyOut = fopen(keyLogFile, "w");
        if (!keyOut) keyOut = stderr;
    }
    const int keyLog = keyLogFile != NULL;

    /* SQLO_CARET_SOLID keeps the caret lit instead of blinking it. The blink is on
       the wall clock, so a screenshot taken when a frame budget runs out catches
       whichever phase the load happened to reach; the headless harness measures the
       blink itself, in frames. See ui.h. */
    A.caretSolid = getenv("SQLO_CARET_SOLID") != NULL;

    gWinW = dev_px(W); gWinH = dev_px(Hh);     /* pixels the framebuffer actually has */
    gLogW = W; gLogH = Hh;                     /* units the layout works in */
    double gateDeadline = 0.0;   /* when --wait-for gives up, in wall-clock ms */
    /* Drawn after the driver signs off, until the picture stops changing. See the
       comment at the gate below for why a count of frames is not the answer. */
    unsigned long long gateHash = 0;  /* the crop as drawn by the frame before this one */
    int  gateSame = 0;           /* frames in a row whose crop hashed the same */
    int  gateFrames = 0;         /* frames drawn since the gate appeared */
    int  gateSettled = 0;        /* the last frame really was a settled one */
    double gateSettleStart = 0.0;/* when the wait for quiescence began */
    double gateRunStart = 0.0;   /* when the current run of equal frames began */
    /* The window system's own road in. Registered before the first frame so that a
       resize arriving during the window's creation is answered too. */
    gResizeDebug = getenv("SQLO_RESIZE_DEBUG") != NULL;
    RGFW_setEventCallback(RGFW_windowRefresh, on_window_event);
    RGFW_setEventCallback(RGFW_windowResized, on_window_event);

    gPrev = ng_now_ms();
    A.dirty = 1;               /* stage 4: the first frame is always drawn */
    long iters = 0;            /* loop iterations - the --frames budget's clock */
    int caretPhLast = -2;      /* the caret phase the last drawn frame showed */
    double animLastMs = 0.0;   /* last animation-only frame (half-rate cap) */
    int animPrev = 0;          /* whether something was moving last iteration */

    while (!A.quit) {
        /* The popup ramps are a pure function of (now - t0), and every open
           handler stamps t0 off this app's clock. The gate below draws a frame
           only when something changed, so a clock stamped only at draw time
           freezes while the loop is parked - and a popup opened after a pause
           is then born mid-ramp or already landed: the reveal plays as its tail
           or not at all, which read as "the animation only plays the first
           time". Stamping the clock every iteration, before the events are
           drained, puts t0 within a millisecond of the click that caused it,
           however long the loop has been parked. The headless harness stamps
           its own virtual clock per frame inside ui_frame instead. The stamp
           sits here rather than inside the handlers that start a ramp (menu,
           context menu, submenu, tree, the two dialog paths) because every one
           of them reads this one clock - and the tooltip delay and the
           double-click window read it too; ui_frame re-stamps on each drawn
           frame, so a reader inside a frame sees the number it always did. */
        A.nowMs = ng_now_ms();
        /* The window manager's close button is not permission to discard work.
           RGFW latches the request in a flag we can clear, so the same question
           the tab strip asks gets asked here, and "Cancel" puts the window back
           the way it was. Only A.quit ends the loop with the request vetoed. */
        if (RGFW_window_shouldClose(gWin)) {
            RGFW_window_setShouldClose(gWin, RGFW_FALSE);
            ui_try_quit(&A);
            A.dirty = 1;   /* the unsaved question, if one opened, is a picture */
        }
        /* the strip's close button: the same question the window manager's close
           asks, asked from inside the surface */
        if (gQuit) {
            gQuit = 0;
            ui_try_quit(&A);
            A.dirty = 1;
        }
        RGFW_event ev;
        while (RGFW_window_checkEvent(gWin, &ev)) {
            if (ev.type == RGFW_eventNone) continue;
            switch (ev.type) {
                case RGFW_mouseMotion:
                    if (mouseDump)
                        fprintf(stderr, "motion  %d %d\n", (int)ev.mouse.x, (int)ev.mouse.y), fflush(stderr);
                    /* a hand-run window drag rides the pointer's own events: the
                       window follows it until the button comes up */
                    if (gDrag) { win_drag_tick(); break; }
                    /* the pointer arrives in pixels and the layout works in logical
                       ones, so the division happens once, here. */
                    ui_mouse_move(&A, (int)((float)ev.mouse.x / gScale),
                                           (int)((float)ev.mouse.y / gScale));
                    if (curLog) {
                        ui_tab* ct = ui_cur(&A);
                        int hov = A.vm.hovered;
                        fprintf(curLog,
                            "cur=%d hov=%d tag=%d nx=%d dragText=%d dragBar=%d dragRow=%d inl=%d mx=%d my=%d gut=%d exW=%d sc=%.2f ntab=%d tc=%d\n",
                            A.cursor, hov,
                            hov >= 0 ? A.vm.n[hov].tagKind : -1,
                            hov >= 0 ? A.vm.n[hov].x : -1,
                            A.dragText, (int)A.dragBar, A.dragRow, A.inl.on,
                            A.mx, A.my, ct ? ct->ed.gutterW : -1,
                            A.explorerW, gScale, A.nTab, A.cur);
                        fflush(curLog);
                    }
                    break;
                case RGFW_mouseButtonPressed:
                    /* RGFW delivers presses and releases as two different event
                       types, not one type with a state flag: with only this case
                       handled, the release falls into default: and is swallowed,
                       so a button stays visually pressed and drags never end. */
                    if (mouseDump)
                        fprintf(stderr, "press   %d %d btn=%d modal=%d panel=%d,%d %dx%d\n",
                                A.mx, A.my, (int)ev.button.value, A.modal.kind,
                                A.modal.px, A.modal.py, A.modal.pw, A.modal.ph), fflush(stderr);
                    if (ev.button.value == RGFW_mouseLeft)
                        ui_mouse_press(&A, A.mx, A.my, 0);
                    else if (ev.button.value == RGFW_mouseRight)
                        ui_mouse_press(&A, A.mx, A.my, 1);
                    break;
                case RGFW_mouseButtonReleased:
                    if (mouseDump)
                        fprintf(stderr, "release %d %d btn=%d modal=%d panel=%d,%d %dx%d\n",
                                A.mx, A.my, (int)ev.button.value, A.modal.kind,
                                A.modal.px, A.modal.py, A.modal.pw, A.modal.ph), fflush(stderr);
                    if (ev.button.value == RGFW_mouseLeft) {
                        /* a splitter drag ends here: the two positions are
                           worth writing down now, not only at quit */
                        int splitWas = A.dragSplit >= 0;
                        win_drag_end();
                        ui_mouse_release(&A, A.mx, A.my, 0);
                        if (splitWas && A.dragSplit < 0) win_geom_save();
                    } else if (ev.button.value == RGFW_mouseRight)
                        ui_mouse_release(&A, A.mx, A.my, 1);
                    break;
                case RGFW_windowMaximized:
                    /* the window manager's own answer to the maximize request -
                       or to a Win+Up, a double click on a title, a tile. The rect
                       before it is the one restore goes back to, and the window
                       is not yet maximised when the event arrives - on X11, where
                       the event carries the pre-maximize geometry. On Win32 the
                       subclass's WM_SIZE has already captured the restore rect
                       from the window placement (rcNormalPosition); the rect the
                       window measures by the time this event is drained is
                       already the maximised one, so nothing is read here. */
#ifndef _WIN32
                    if (!gMax) {
                        RGFW_window_getPosition(gWin, &gDragRect.x, &gDragRect.y);
                        RGFW_window_getSize(gWin, &gDragRect.w, &gDragRect.h);
                    }
#endif
                    gMax = 1; A.maximized = 1; A.dirty = 1;
                    break;
                case RGFW_windowRestored:
                    gMax = 0; A.maximized = 0; A.dirty = 1;
                    break;
                case RGFW_mouseScroll:
                    ui_wheel(&A, A.mx, A.my, (int)ev.delta.y, (int)ev.delta.x);
                    break;
                case RGFW_mouseLeave:
                    /* no motion event follows once the pointer is gone, so a
                       hovered button would keep its highlight until the pointer
                       comes back */
                    ui_mouse_move(&A, -1, -1);
                    break;
                case RGFW_keyPressed:
                    if (keyLog) fprintf(keyOut, "key    press  v=%-4d mods=%d repeat=%d\n",
                                        (int)ev.key.value, (int)ev.key.mod, (int)ev.key.repeat), fflush(keyOut);
                    ui_key(&A, ui_key_of(ev.key.value), ui_mods_of(ev.key.mod), 1);
                    break;
                case RGFW_keyReleased:
                    if (keyLog) fprintf(keyOut, "key    releas v=%-4d mods=%d\n",
                                        (int)ev.key.value, (int)ev.key.mod), fflush(keyOut);
                    ui_key(&A, ui_key_of(ev.key.value), ui_mods_of(ev.key.mod), 0);
                    break;
                case RGFW_keyChar:
                    if (keyLog) fprintf(keyOut, "char            cp=%d\n", (int)ev.keyChar.value), fflush(keyOut);
                    ui_char(&A, ev.keyChar.value);
                    break;
                /* RGFW_windowResized and RGFW_windowRefresh have no case here: both
                   are answered by on_window_event, which fires when the event is
                   made rather than when this loop gets round to reading it. That is
                   the difference that matters during a drag - and answering in one
                   place means the loop cannot also answer it, twice, at two sizes. */
                case RGFW_scaleUpdated: {
                    /* Dragged onto a display that counts pixels differently. The
                       window keeps the size it was asked for, which means it has to
                       be re-sized in the new pixels, and one thing inside it was
                       baked at the old size: the glyph atlas. */
                    float want = ev.scale.x > 0.0f ? ev.scale.x : 1.0f;
                    if (want != gScale) {
                        if (!sqlo_host_rescale(&H, want)) gScale = want;
                        A.scale = gScale;
                        /* the size asked for is the surface's, and the ask is
                           the surface: RGFW's Win32 resize adds the frame of
                           its own accord (the same reading argued at the
                           startup monitor-scale resize above), so the client
                           lands on dev_px of the logical size the layout kept,
                           and not a frame past it. */
                        RGFW_window_resize(gWin, dev_px(gLogW), dev_px(gLogH));
                        printf("SQLon: this display says a pixel is %.2f - glyphs rebaked\n",
                               (double)gScale);
                        A.dirty = 1;   /* the rebaked glyphs and new size are a picture */
                    }
                    break;
                }
                default: break;
            }
        }

        /* ---- stage 4: draw only when something changed ----------------------
           The loop draws a frame when the picture is stale - an input handler
           raised a->dirty - or when something is still moving: a caret blink
           about to flip (ui_caret_phase), an ng_expand ramp still travelling,
           a hover cross-fade still running, a tooltip's delay not yet up, or
           the database list's worker not yet answered (ui_anim_live). A clean
           iteration skips the frame whole - no clear, no draw, no swap - while
           the drain above still ran, so every event is answered within a
           millisecond. run_frame itself is unchanged, and the paths that must
           always draw still call it: the window event callback (resize,
           refresh) and the gate below. The caret phase is tracked here rather
           than in the app because it is the host's clock the blink rides on,
           and the phase - not the frame - is what the picture turns on. */
        iters++;
        double now = ng_now_ms();
        /* A size event the gate coalesced (see on_window_event): the loop answers
           it at the same bounded rate, so neither road outruns the gate. */
        if (gResizePend && now - gResizeGateMs >= SQLO_RESIZE_GATE_MS) {
            gResizePend = 0;
            gResizeGateMs = now;
            A.dirty = 1;
        }
        int caretPh = ui_caret_phase(&A, now);
        if (caretPh != caretPhLast) { caretPhLast = caretPh; A.dirty = 1; }
        int animLive = ui_anim_live(&A, now);
        /* Animation-only ticks run at half rate. During a pointer sweep a hover
           cross-fade is essentially always in flight, and drawing every vsync
           tick of a 300 ms fade spends a full frame per tick on pixels that
           change by imperceptible amounts - the hover CPU. Input-driven frames (dirty) keep the full rate, so nothing
           answers slower than before. The moment movement ends the gate below
           is forced once, so a ramp that finishes between two half-rate ticks
           still lands its settled pixels instead of parking mid-fade. */
        int animDue = !A.dirty && animLive && (now - animLastMs >= 33.0);
        if (!animLive && animPrev) A.dirty = 1;
        animPrev = animLive;
        if (A.dirty || animDue) {
            A.dirty = 0;
            animLastMs = now;
            run_frame();
            /* No re-raise here: re-raising dirty on every animation frame would
               let the half-rate cap above be bypassed exactly while animations
               run. The settled-pixels guarantee moved up to the true-to-false
               force: the iteration that notices movement ending raises dirty
               once, so a ramp that lands between two half-rate ticks still
               reaches the screen before the gate parks. */
        } else {
            /* Nothing changed and nothing is moving. The window keeps the last
               picture - the compositor holds it, exactly as a stopped animation
               would - events keep being drained every iteration, so nothing is
               ever more than a millisecond from the frame that answers it, and
               the thread parks instead of spinning through the window system a
               thousand times a second. The old loop waited a sixteenth of a
               second between drains when vsync was on; this is no latency the
               old loop did not already have. */
#if defined(_WIN32)
            Sleep(1);
#else
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = 1000000;
            nanosleep(&ts, NULL);
#endif
        }
        /* The picture is taken when the input has finished, not when a frame budget
           happens to run out. The desktop test suite drives this binary from a
           second process that moves a pointer and presses keys, and a shot taken
           on the budget can be taken before the last event has been drawn -
           which then reads as "the click was not delivered" on a machine busy
           enough to be slow. The driver says it is finished by writing the file
           named by --wait-for; the budget stays as the ceiling, so a driver that
           dies cannot hang the run. The budget is counted in loop iterations,
           not drawn frames: with the dirty flag an idle app draws nothing, and
           a budget in drawn frames could then never be spent. An iteration is
           spent whether or not the iteration drew, and once the budget is met
           the gate below decides from the wall clock and the driver's file. */
        if (maxFrames >= 0 && iters >= maxFrames) {
            /* Draw on, once the gate is up, until the picture stops changing - and
               then take it. The events the driver sent are on their way through the
               X server, and the picture has to be of the state they leave behind
               rather than of whichever frame was drawing when the gate file
               appeared. The wait is on this process's own state: hash what the
               last frame drew, and stop when several frames in a row draw the
               same thing. The driver decides the gate is up by grabbing the
               *window* and seeing it stop changing, which on a loaded machine it
               can do while this process has not been scheduled at all - an
               unrepainted window is an unchanging window, and a queue that has
               not drained yet is a photograph of the press without the release.
               Nothing outside this program knows when it has settled. */
            if (waitPath && gateWritten(waitPath)) {
                int rx = crop[2] > 0 ? crop[0] : 0, ry = crop[3] > 0 ? crop[1] : 0;
                int rw = crop[2] > 0 ? crop[2] : H.pxW, rh = crop[3] > 0 ? crop[3] : H.pxH;
                unsigned long long hv = 0;
                if (!sqlo_host_hash_rect(&H, &hv, rx, ry, rw, rh)) {
                    if (gateFrames > 0 && hv == gateHash) {
                        if (!gateSame) gateRunStart = ng_real_ms();
                        gateSame++;
                    } else gateSame = 0;
                    gateHash = hv;
                }
                gateFrames++;
                /* Quiescence, not a count. Three identical frames and at least six
                   frames since the sign-off - the first frames after a gate are the
                   queue draining, not the settling - and those frames have to span a
                   stretch of time, because a frame here costs 15 ms or 150 ms
                   depending on what else the machine is doing, and a window of frames
                   is not a window of time. An event still in the X connection is not
                   a changed pixel yet; the wait is what lets it become one. The
                   ceiling is in wall clock for the opposite reason: a window that
                   animates forever - a blinking caret, say - never stops changing,
                   and a test that waits forever is a test that never fails. */
                if (gateSettleStart == 0.0) gateSettleStart = ng_real_ms();
                int quiet = gateSame >= 3 && gateFrames >= 6 &&
                            ng_real_ms() - gateRunStart >= 600.0;
                if (!quiet && ng_real_ms() - gateSettleStart < 5000.0) continue;
                gateSettled = quiet;
            }
            if (waitPath && !gateWritten(waitPath)) {
                /* Measured against the clock rather than a count of extra frames:
                   this binary draws as fast as the GPU (or llvmpipe) lets it, so a
                   frame budget is not a duration. The window stays live while
                   waiting - a picture of a window that stopped painting is not a
                   picture of the settled state. */
                if (gateDeadline == 0.0) gateDeadline = ng_now_ms() + 15000.0;
                if (ng_now_ms() < gateDeadline) continue;
                fprintf(stderr, "SQLon: --wait-for %s never appeared within 15 s; "
                                "shot taken on the frame budget. The driver for this case "
                                "did not sign off, so the picture is of whenever the frame "
                                "budget ran out - which is the flake this option exists to "
                                "remove.\n", waitPath);
            }
            if (getenv("SQLO_GATE_DEBUG"))
                fprintf(stderr, "gate: %d frames since sign-off, %d identical in a row, %s\n",
                        gateFrames, gateSame, gateSettled ? "settled" : "CEILING");
            if (shotPath) {
                if (crop[2] > 0 && crop[3] > 0) shot_crop(&H, shotPath, crop[0], crop[1], crop[2], crop[3]);
                else                            sqlo_host_shot(&H, shotPath);
            }
            break;
        }
    }

    /* the last word before the state goes: whatever the window ended as -
       moved, resized, split, maximised (its restore rect, not its bounds) -
       is what the next start opens with */
    win_geom_save();

    if (keyLog && keyOut != stderr) fclose(keyOut);
    ui_free(&A);
    sqlo_host_free(&H);
    RGFW_window_close(gWin);
    RGFW_deinit();
    return 0;
}

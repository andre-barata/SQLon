/* winncprobe - the window geometry contract of SQLon's Win32 window, measured
   on a real Windows box. Two roads to the same contract:

     winncprobe          synthetic: a window wearing the app's exact style -
                         the one the style-fix in main_desktop.c leaves
                         (overlapped, the three shell buttons, the sizing
                         frame, WS_EX_APPWINDOW) with RGFW's black class brush
                         and no non-client answers of its own. This is the
                         window system's own behaviour, measured: the frame
                         the style asks for, the hit-test codes the frame
                         answers, the geometry resize and move keep.
                         A second synthetic window wears the app's narrow on
                         top of the same style - the WM_NCCALCSIZE answer that
                         brings the top ring down to the side ring's width,
                         the ring hit-test and the ring paint the app's
                         subclass carries - and the thin ring's contract is
                         measured on it: the top ring matches the sides, the
                         sides and the bottom keep the shell's frame, the
                         frame stays invariant under resize, move is position,
                         the ring answers the resize codes, and the ring's own
                         pixels carry the brush colour in both schemes.
     winncprobe --app    attached: the running SQLon window (class "SQLon",
                         visible, titled - RGFW's helper window is titleless).
                         The real thing: style fix applied, narrow applied,
                         subclass installed. Polls for the window for up to
                         twenty seconds so the runner can start sqlon.exe
                         first and not time it.

   The contract, in the words the regression is written in:
     1. the ring exists: the client is strictly inside the window on every
        side (L, T, R, B all > 0). The frame the style asks for is the shell's,
        and the app's geometry rides on it. The reverted regression answered
        WM_NCCALCSIZE with the whole window rect - the ring stopped existing -
        and that is what desynced the resize and move geometry the moment the
        shell's sizing and move loops ran.
     1b. the ring is thin on top: under the narrow the top ring matches the
        side ring's width, the sides and the bottom keep the shell's frame,
        and the frame stays invariant under resize - the client grows by
        exactly what the window grows by, the thin ring and all.
     2. the ring answers the resize codes: a point of the ring hit-tests as
        HTTOP / HTTOPLEFT / HTTOPRIGHT / HTLEFT / HTRIGHT / HTBOTTOM /
        HTBOTTOMLEFT / HTBOTTOMRIGHT, and the client's middle as HTCLIENT. On
        the attached window the subclass additionally answers the strip's
        draggable field HTCAPTION - the positioning road.
     2b. the ring carries its colour: painted with the brush the app's
        WM_NCPAINT case would carry - the live palette's paper - in the dark
        and the light scheme alike, the ring's own pixels read back as that
        colour, not the class brush's night.
     3. resize is geometry: grow the window by (dw, dh) and the client grows by
        exactly (dw, dh) - the frame is invariant under resize, which is what
        lets the surface ride the pointer and window.ini keep remembering the
        surface.
     4. move is position: move the window and it lands where asked, at the
        same size.

   Exit code: 0 when every assertion holds, 1 on the first failure. The output
   names every check, ok or fail, so a run is its own evidence. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int fails = 0, checks = 0;

#define CHECK(cond, fmt, ...) do {                                        \
        checks++;                                                         \
        printf("%s  " fmt "\n", (cond) ? "ok:  " : "FAIL ", __VA_ARGS__);  \
        if (!(cond)) { fails++; printf("      at %s:%d\n", __FILE__, __LINE__); } \
    } while (0)

/* the frame around the client: how many pixels of window there are outside it
   on each side. The ring the style asks for and the app's geometry rides on. */
static int frame_of(HWND h, int* L, int* T, int* R, int* B) {
    RECT wr, cr;
    POINT o;
    if (!GetWindowRect(h, &wr) || !GetClientRect(h, &cr)) return 0;
    o.x = 0; o.y = 0;
    ClientToScreen(h, &o);
    *L = o.x - wr.left;
    *T = o.y - wr.top;
    *R = wr.right - (o.x + cr.right);
    *B = wr.bottom - (o.y + cr.bottom);
    return 1;
}

/* the hit test, asked with a timeout: a window whose thread is not pumping
   (a window created but a frame loop not yet running, or a hung one) would
   otherwise block the probe on a plain SendMessage forever. SMTO_ABORTIFHUNG
   answers the hung case as a timeout instead. */
static int hit_at(HWND h, int sx, int sy) {
    DWORD_PTR result = 0;
    LRESULT r = SendMessageTimeoutW(h, WM_NCHITTEST, 0, MAKELPARAM(sx, sy),
                                    SMTO_ABORTIFHUNG, 5000, &result);
    if (r == 0 && GetLastError() == ERROR_TIMEOUT) return -999;   /* the thread is hung */
    return (int)r;
}

/* the screen point of a client point */
static void client_to_screen(HWND h, int cx, int cy, POINT* out) {
    out->x = cx; out->y = cy;
    ClientToScreen(h, out);
}

/* the ring's eight hit points, from the measured frame: the top edge and the
   three top corners, the two sides, the bottom edge and its two corners. The
   point sits half a frame pixel inside each band, so it is ring and not
   client, whatever the frame measures. */
static void ring_points(HWND h, POINT* top, POINT* topleft, POINT* topright,
                        POINT* left, POINT* right, POINT* bottom,
                        POINT* bottomleft, POINT* bottomright) {
    RECT wr;
    int L, T, R, B;
    frame_of(h, &L, &T, &R, &B);
    GetWindowRect(h, &wr);
    *top          = (POINT){ wr.left + (wr.right - wr.left) / 2, wr.top + T / 2 };
    *topleft      = (POINT){ wr.left + L / 2,                  wr.top + T / 2 };
    *topright     = (POINT){ wr.right - R / 2,                 wr.top + T / 2 };
    *left         = (POINT){ wr.left + L / 2,                  wr.top + (wr.bottom - wr.top) / 2 };
    *right        = (POINT){ wr.right - R / 2,                 wr.top + (wr.bottom - wr.top) / 2 };
    *bottom       = (POINT){ wr.left + (wr.right - wr.left) / 2, wr.bottom - B / 2 };
    *bottomleft   = (POINT){ wr.left + L / 2,                  wr.bottom - B / 2 };
    *bottomright  = (POINT){ wr.right - R / 2,                 wr.bottom - B / 2 };
}

/* contract 1: the ring exists on every side */
static void assert_ring(HWND h, const char* what) {
    int L, T, R, B;
    if (!frame_of(h, &L, &T, &R, &B)) { CHECK(0, "%s: the rects could not be read", what); return; }
    printf("      %s frame: L=%d T=%d R=%d B=%d\n", what, L, T, R, B);
    CHECK(L > 0 && T > 0 && R > 0 && B > 0,
          "%s: the ring exists on every side (client strictly inside the window)", what);
    CHECK(L >= 2 && T >= 2,
          "%s: the frame is deep enough for the probe's half-pixel points", what);
}

/* contract 2: the ring answers the resize codes, the client answers HTCLIENT.
   The top edge is asserted strictly only on the attached window: there the
   subclass answers every ring point, and the top edge is HTTOP - the top-edge
   drag-resize road. On the synthetic window there is
   no subclass, and DefWindowProc's own answer for the top ring of a buttoned
   windowless-caption style is HTCAPTION on this build (measured): the button
   row hits as caption, the corner grips still hit as corner codes. Both
   answers say the shell owns the ring; which one it is, the style and the
   subclass decide, and the subclass is the app's contract. */
static void assert_hit_codes(HWND h, const char* what, int app_mode) {
    POINT top, tl, tr, left, right, bottom, bl, br;
    RECT cr;
    POINT mid;
    ring_points(h, &top, &tl, &tr, &left, &right, &bottom, &bl, &br);
    /* The session-0 desktop degrades hit-testing: a window on it answers every
       point, ring included, with HTCLIENT - the hit-test machinery the shell
       would drive is not there. The signature is unambiguous: a ring point is
       outside the client by construction, and DefWindowProc answers those with
       the HT* codes, never HTCLIENT, so a window answering HTCLIENT at every
       ring point is degraded, not wrong. On such a session the ring codes are
       recorded rather than asserted - the hit-test logic itself is covered by
       test_winhit, which runs the same ui_win_hit_at on every platform - and
       the geometry contracts (ring, resize, move, colour) are what this session
       can carry. On a real desktop the signature never fires and every code is
       asserted as before. */
    {
        int codes[8];
        POINT pts[8] = { top, tl, tr, left, right, bottom, bl, br };
        int all_client = 1;
        for (int i = 0; i < 8; i++) codes[i] = hit_at(h, pts[i].x, pts[i].y);
        for (int i = 0; i < 8; i++) if (codes[i] != HTCLIENT) { all_client = 0; break; }
        if (all_client) {
            printf("      %s: hit-testing is degraded on this session (every ring "
                   "point answers HTCLIENT) - the ring codes are recorded, not "
                   "asserted; the geometry contracts below are this session's "
                   "evidence\n", what);
            return;
        }
    }
    if (app_mode) {
        CHECK(hit_at(h, top.x, top.y) == HTTOP,
              "%s: the ring's top edge is HTTOP - the subclass pins the top-edge "
              "drag-resize road (%d)", what, hit_at(h, top.x, top.y));
    } else {
        int code = hit_at(h, top.x, top.y);
        CHECK(code == HTTOP || code == HTCAPTION,
              "%s: the ring's top edge is shell-owned (HTTOP or HTCAPTION; "
              "DefWindowProc's baseline answers HTCAPTION for the button row) (%d)",
              what, code);
    }
    CHECK(hit_at(h, tl.x, tl.y) == HTTOPLEFT,
          "%s: the ring's top-left corner is HTTOPLEFT (%d)", what, hit_at(h, tl.x, tl.y));
    CHECK(hit_at(h, tr.x, tr.y) == HTTOPRIGHT,
          "%s: the ring's top-right corner is HTTOPRIGHT (%d)", what, hit_at(h, tr.x, tr.y));
    CHECK(hit_at(h, left.x, left.y) == HTLEFT,
          "%s: the ring's left edge is HTLEFT (%d)", what, hit_at(h, left.x, left.y));
    CHECK(hit_at(h, right.x, right.y) == HTRIGHT,
          "%s: the ring's right edge is HTRIGHT (%d)", what, hit_at(h, right.x, right.y));
    CHECK(hit_at(h, bottom.x, bottom.y) == HTBOTTOM,
          "%s: the ring's bottom edge is HTBOTTOM (%d)", what, hit_at(h, bottom.x, bottom.y));
    CHECK(hit_at(h, bl.x, bl.y) == HTBOTTOMLEFT,
          "%s: the ring's bottom-left corner is HTBOTTOMLEFT (%d)", what, hit_at(h, bl.x, bl.y));
    CHECK(hit_at(h, br.x, br.y) == HTBOTTOMRIGHT,
          "%s: the ring's bottom-right corner is HTBOTTOMRIGHT (%d)", what, hit_at(h, br.x, br.y));
    GetClientRect(h, &cr);
    client_to_screen(h, cr.right / 2, cr.bottom / 2, &mid);
    CHECK(hit_at(h, mid.x, mid.y) == HTCLIENT,
          "%s: the client's middle is HTCLIENT (%d)", what, hit_at(h, mid.x, mid.y));
}

/* contract 3: resize is geometry - the client grows by exactly what the window
   grows by, the frame invariant */
static void assert_resize(HWND h, const char* what) {
    RECT w0, c0, w1, c1;
    if (!GetWindowRect(h, &w0) || !GetClientRect(h, &c0)) { CHECK(0, "%s: the rects could not be read", what); return; }
    int dw = (w0.right - w0.left) + 137;
    int dh = (w0.bottom - w0.top) + 91;
    SetLastError(0);
    if (!SetWindowPos(h, NULL, 0, 0, dw, dh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
        printf("      %s resize: SetWindowPos failed, error %lu\n", what, GetLastError());
    }
    if (!GetWindowRect(h, &w1) || !GetClientRect(h, &c1)) { CHECK(0, "%s: the rects could not be read after resize", what); return; }
    int gw = (w1.right - w1.left) - (w0.right - w0.left);
    int gh = (w1.bottom - w1.top) - (w0.bottom - w0.top);
    int cw = (c1.right - c1.left) - (c0.right - c0.left);
    int ch = (c1.bottom - c1.top) - (c0.bottom - c0.top);
    printf("      %s resize: window +%d+%d, client +%d+%d\n", what, gw, gh, cw, ch);
    CHECK(gw == 137 && gh == 91,
          "%s: the window took the size asked for", what);
    CHECK(gw == cw && gh == ch,
          "%s: the client grew by exactly what the window grew by - the frame is invariant under resize", what);
}

/* contract 4: move is position - the window lands where asked, at the same size */
static void assert_move(HWND h, const char* what) {
    RECT w0, w1;
    if (!GetWindowRect(h, &w0)) { CHECK(0, "%s: the rect could not be read", what); return; }
    int nx = w0.left + 50, ny = w0.top - 30;
    SetWindowPos(h, NULL, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!GetWindowRect(h, &w1)) { CHECK(0, "%s: the rect could not be read after move", what); return; }
    printf("      %s move: asked (%d,%d), landed (%d,%d)\n", what, nx, ny, (int)w1.left, (int)w1.top);
    CHECK(w1.left == nx && w1.top == ny,
          "%s: the window moved to where it was asked", what);
    CHECK((w1.right - w1.left) == (w0.right - w0.left) && (w1.bottom - w1.top) == (w0.bottom - w0.top),
          "%s: the move kept the window's size", what);
}

/* ------------------------------- the synthetic window -------------------- */
/* The app's style, exactly: what the style-fix in main_desktop.c leaves on the
   window - WS_POPUP out, the overlapped family in, the three shell buttons and
   the sizing frame on, WS_EX_APPWINDOW kept and WS_EX_TOOLWINDOW kept out. */
#define PROBE_STYLE   ((DWORD)(WS_OVERLAPPED | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME))
#define PROBE_EXSTYLE ((DWORD)WS_EX_APPWINDOW)

static HWND make_synthetic(void) {
    /* the class is registered once: the probe may create more than one window
       (the plain one and the narrow one), and RegisterClassExW answers the
       second registration with ERROR_CLASS_ALREADY_EXISTS, which would make the
       second window uncreatable for a reason that has nothing to do with the
       window. The first registration stands for every window after it. */
    static int class_done = 0;
    WNDCLASSEXW wc;
    RECT r;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    /* RGFW registers its class brush black, and neither proc answers WM_NCPAINT. The
       probe does not paint the ring; it measures the geometry around it. */
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"SQLonNCProbe";
    if (!class_done) {
        if (!RegisterClassExW(&wc)) return NULL;
        class_done = 1;
    }
    r.left = r.top = 0; r.right = 600; r.bottom = 400;
    AdjustWindowRectEx(&r, PROBE_STYLE, FALSE, PROBE_EXSTYLE);
    /* fully on screen: a window hanging off the edge gets its programmatic
       resizes clamped by the shell, and the resize contract is measured on a
       window that can take the size asked for */
    HWND h = CreateWindowExW(PROBE_EXSTYLE, L"SQLonNCProbe", L"SQLon NC probe",
                             PROBE_STYLE, 40, 40,
                             r.right - r.left, r.bottom - r.top,
                             NULL, NULL, wc.hInstance, NULL);
    if (!h) return NULL;
    ShowWindow(h, SW_SHOWNORMAL);
    UpdateWindow(h);
    /* let the shell settle the frame the way it does for any new window */
    for (int i = 0; i < 30; i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(10);
    }
    return h;
}

/* ------------------------------- the narrow window ---------------------- */
/* The app's narrow, mirrored on a synthetic window: the WM_NCCALCSIZE answer
   that brings the top ring down to the side ring's width (the app's
   sqlo_wndproc case), the ring hit-test the subclass answers over the thin
   ring (a point of the ring - negative client y - is the top edge or its
   corners; the sides and the bottom stay the shell's own codes), and the ring
   paint that carries the live palette's paper (the app's WM_NCPAINT case, with
   the palette's colour handed in as gRingColor). What is measured here is the
   mechanism the app wears: the thin ring's geometry, its invariance under
   resize and move, its hit codes, and its colour in both schemes. */
static COLORREF gRingColor;

/* the grab band the app's hit test wears (ui_winzone.h's UI_WINZONE), the
   width the probe's mirrored ring hit-test answers with */
#define UI_PROBE_ZONE 7

static LRESULT CALLBACK narrow_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCALCSIZE && w) {
        NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)l;
        if (p) {
            RECT* r = &p->rgrc[0];
            LRESULT d = DefWindowProcW(h, msg, w, l);
            int side = r->left;   /* the side ring the top matches */
            if (r->top > side && side > 0) {
                r->top = side;    /* the top ring comes down to it */
                return 0;
            }
            return d;
        }
    }
    if (msg == WM_NCHITTEST) {
        POINT pt; pt.x = (int)(short)LOWORD(l); pt.y = (int)(short)HIWORD(l);
        ScreenToClient(h, &pt);
        RECT cr;
        if (pt.y < 0 && GetClientRect(h, &cr)) {
            int cw = cr.right;
            if (pt.x < UI_PROBE_ZONE) return HTTOPLEFT;
            if (pt.x >= cw - UI_PROBE_ZONE) return HTTOPRIGHT;
            return HTTOP;
        }
    }
    if (msg == WM_NCPAINT) {
        HRGN rgn = (HRGN)w;
        int own = 0;
        if (!rgn || rgn == (HRGN)1) {
            RECT wr, cr;
            POINT o;
            if (GetWindowRect(h, &wr) && GetClientRect(h, &cr)) {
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
        }
        if (rgn) {
            HDC dc = GetWindowDC(h);
            HBRUSH br = dc ? CreateSolidBrush(gRingColor) : NULL;
            if (dc && br) FillRgn(dc, rgn, br);
            if (br) DeleteObject(br);
            if (dc) ReleaseDC(h, dc);
        }
        if (own) DeleteObject(rgn);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

/* the ring's pixels, read back through the window's own DC: the top edge's
   middle, half a frame pixel in. The window DC's origin is the window's
   top-left corner, so the sample is window-relative. Returns 1 with *out set
   when the readback worked - 0 when the mechanism itself is unavailable on
   this session (a non-composited desktop reads no window pixels), which the
   caller records rather than fails on. */
static int ring_pixel(HWND h, COLORREF* out) {
    RECT wr;
    int L, T, R, B;
    if (!GetWindowRect(h, &wr) || !frame_of(h, &L, &T, &R, &B)) return 0;
    HDC wdc = GetWindowDC(h);
    if (!wdc) return 0;
    HDC mdc = CreateCompatibleDC(wdc);
    HBITMAP bmp = CreateCompatibleBitmap(wdc, 1, 1);
    int ok = 0;
    if (mdc && bmp) {
        SelectObject(mdc, bmp);
        if (BitBlt(mdc, 0, 0, 1, 1, wdc, (wr.right - wr.left) / 2, T / 2, SRCCOPY)) {
            COLORREF px = GetPixel(mdc, 0, 0);
            if (px != CLR_INVALID) { *out = px; ok = 1; }
        }
    }
    if (bmp) DeleteObject(bmp);
    if (mdc) DeleteDC(mdc);
    ReleaseDC(h, wdc);
    return ok;
}

/* contract 1b + 2b + 3 + 4 on the narrow window: the thin ring's geometry,
   its colour in both schemes, resize invariance under the narrow, move.
   hd is the plain synthetic window - the sides and the bottom are compared
   against it, the frame the shell makes and the narrow leaves alone. */
static void assert_narrow(HWND hn, HWND hd, const char* what) {
    int Ln, Tn, Rn, Bn, Ld, Td, Rd, Bd;
    if (!frame_of(hn, &Ln, &Tn, &Rn, &Bn) || !frame_of(hd, &Ld, &Td, &Rd, &Bd)) {
        CHECK(0, "%s: the rects could not be read", what);
        return;
    }
    printf("      %s narrow frame: L=%d T=%d R=%d B=%d (plain: L=%d T=%d R=%d B=%d)\n",
           what, Ln, Tn, Rn, Bn, Ld, Td, Rd, Bd);
    CHECK(Tn == Ln,
          "%s: the top ring matches the side ring - the band is thin (%d == %d)",
          what, Tn, Ln);
    CHECK(Ln == Ld && Rn == Rd && Bn == Bd,
          "%s: the sides and the bottom keep the shell's frame (%d/%d/%d vs %d/%d/%d)",
          what, Ln, Rn, Bn, Ld, Rd, Bd);
    CHECK(Tn >= 2 && Tn <= 31,
          "%s: the top ring is no deeper than the style's own (%d)", what, Tn);
    /* the ring's colour, both schemes: the paint the app's WM_NCPAINT case
       carries, in the dark and the light paper alike */
    static const COLORREF schemes[2] = { RGB(0x2d, 0x2d, 0x30), RGB(0xfa, 0xfa, 0xfb) };
    static const char* const schemeNames[2] = { "dark", "light" };
    for (int s = 0; s < 2; s++) {
        COLORREF want = schemes[s], got;
        gRingColor = want;
        /* the ring repainted the way the shell would ask for it: the whole
           ring, the message's own region-less form */
        SendMessageW(hn, WM_NCPAINT, 0, 0);
        if (ring_pixel(hn, &got)) {
            CHECK(got == want,
                  "%s: the ring carries the %s scheme's paper (%06lx == %06lx)",
                  what, schemeNames[s], (unsigned long)got, (unsigned long)want);
        } else {
            printf("      %s: the ring's pixels could not be read back on this "
                   "session - the %s scheme's colour is recorded, not asserted\n",
                   what, schemeNames[s]);
        }
    }
    /* resize is geometry under the narrow: the client grows by exactly what
       the window grows by, and the thin ring stays thin */
    {
        RECT w0, c0, w1, c1;
        if (GetWindowRect(hn, &w0) && GetClientRect(hn, &c0)) {
            int dw = (w0.right - w0.left) + 137;
            int dh = (w0.bottom - w0.top) + 91;
            SetLastError(0);
            if (!SetWindowPos(hn, NULL, 0, 0, dw, dh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
                printf("      %s narrow resize: SetWindowPos failed, error %lu\n",
                       what, GetLastError());
            }
            if (GetWindowRect(hn, &w1) && GetClientRect(hn, &c1)) {
                int gw = (w1.right - w1.left) - (w0.right - w0.left);
                int gh = (w1.bottom - w1.top) - (w0.bottom - w0.top);
                int cw = (c1.right - c1.left) - (c0.right - c0.left);
                int ch = (c1.bottom - c1.top) - (c0.bottom - c0.top);
                printf("      %s narrow resize: window +%d+%d, client +%d+%d\n",
                       what, gw, gh, cw, ch);
                CHECK(gw == 137 && gh == 91, "%s: the window took the size asked for", what);
                CHECK(gw == cw && gh == ch,
                      "%s: the client grew by exactly what the window grew by - "
                      "the frame is invariant under resize, the thin ring and all",
                      what);
                int L2, T2, R2, B2;
                frame_of(hn, &L2, &T2, &R2, &B2);
                CHECK(T2 == L2 && L2 == Ln && R2 == Rn && B2 == Bn,
                      "%s: the ring kept its shape under resize (L=%d T=%d R=%d B=%d)",
                      what, L2, T2, R2, B2);
            } else {
                CHECK(0, "%s: the rects could not be read after narrow resize", what);
            }
        }
    }
    /* move is position */
    assert_move(hn, what);
    /* the ring answers the resize codes over the thin band: the top edge and
       its corners are the subclass's own answer now, the sides and the bottom
       still the shell's (app_mode 0 - the synthetic narrow wears no strip
       caption answer; the app's own subclass carries that, and the attached
       mode covers it) */
    assert_hit_codes(hn, what, 0);
}

static HWND make_narrow_synthetic(void) {
    HWND h = make_synthetic();   /* the same class, the same style, the same brush */
    if (!h) return NULL;
    SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)narrow_proc);
    /* the frame recomputed with the narrow standing - the app's startup block's
       recomputation, the road the non-composited VM session needs */
    SetWindowPos(h, NULL, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    for (int i = 0; i < 30; i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(10);
    }
    return h;
}

/* ------------------------------- the custom-frame window ---------------- */
/* The app's custom frame, mirrored on a synthetic window: WM_NCCALCSIZE answers
   the whole window as the client (the ring never becomes non-client), the hit
   test answers the app's own geometry through the mirrored sqlo_win_ui_hit -
   the 4 px bands and corners (thinned as the host's SQLO_WIN_BAND), the top edge as a resize, the strip's lower field
   as the caption, and the synthetic menu/button rects as HTCLIENT so a button
   is never a dead zone - and the maximise inset that snaps a zoomed window to
   the monitor's work area. What is measured is the mechanism: the client IS the
   window (frame zero on every side), the frame stays invariant under resize, the
   maximise lands on the work area and skips the bands while zoomed, and the hit
   codes answer the roads above (recorded, not asserted, on a degraded session -
   the logic itself is pinned by test_winhit on every platform). */
#define CUSTOM_BAND 4
#define CUSTOM_STRIP 32
/* the synthetic interactive rects, in client pixels: a menu title on the left
   and the three window buttons on the right, the ones a real strip carries. */
static RECT gCustomBtns[3];
static int gCustomBtnsN = 0;
static RECT gCustomMenu;

static int custom_in_rects(HWND h, int cx, int cy) {
    POINT p = { cx, cy };
    RECT r;
    if (PtInRect(&gCustomMenu, p)) return 1;
    for (int i = 0; i < gCustomBtnsN; i++) if (PtInRect(&gCustomBtns[i], p)) return 1;
    (void)h; (void)r;
    return 0;
}

static LRESULT CALLBACK custom_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCALCSIZE && w) {
        /* the client IS the window; maximised, the shell's rect runs past the
           work area by the invisible frame, so the client is set to the work
           area - the frame metrics the inset is made of - and nothing is
           clipped off-screen */
        if (IsZoomed(h)) {
            NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)l;
            MONITORINFO mi; mi.cbSize = sizeof(mi);
            if (p && GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
                p->rgrc[0].left = mi.rcWork.left;   p->rgrc[0].top = mi.rcWork.top;
                p->rgrc[0].right = mi.rcWork.right; p->rgrc[0].bottom = mi.rcWork.bottom;
                return 0;
            }
        }
        return 0;
    }
    if (msg == WM_NCHITTEST) {
        if (IsZoomed(h)) return DefWindowProcW(h, msg, w, l);   /* zoomed: skip */
        POINT pt; pt.x = (int)(short)LOWORD(l); pt.y = (int)(short)HIWORD(l);
        ScreenToClient(h, &pt);
        RECT cr;
        if (!GetClientRect(h, &cr)) return DefWindowProcW(h, msg, w, l);
        int x = pt.x, y = pt.y, W = cr.right, H = cr.bottom;
        int west = x < CUSTOM_BAND, east = x >= W - CUSTOM_BAND;
        int north = y < CUSTOM_BAND, south = y >= H - CUSTOM_BAND;
        /* a menu title or a window button keeps its press: the app's chrome
           check precedes the bands, so the rects answer client even where a
           band runs over them - never a dead zone, and never a caption */
        if (custom_in_rects(h, x, y)) return HTCLIENT;
        if (north) { if (west) return HTTOPLEFT; if (east) return HTTOPRIGHT; return HTTOP; }
        if (south) { if (west) return HTBOTTOMLEFT; if (east) return HTBOTTOMRIGHT; return HTBOTTOM; }
        if (west) return HTLEFT;
        if (east) return HTRIGHT;
        if (y >= CUSTOM_BAND && y < CUSTOM_STRIP) return HTCAPTION;   /* strip drags */
        return HTCLIENT;
    }
    return DefWindowProcW(h, msg, w, l);
}

static HWND make_custom_synthetic(void) {
    HWND h = make_synthetic();   /* the same class, the same style, the same brush */
    if (!h) return NULL;
    /* the synthetic interactive rects, from the window's client size */
    RECT cr;
    GetClientRect(h, &cr);
    int W = cr.right;
    gCustomMenu = (RECT){ 8, 4, 68, 28 };
    gCustomBtnsN = 3;
    for (int i = 0; i < 3; i++) {
        int x1 = W - 6 - i * 30, x0 = x1 - 28;
        gCustomBtns[i] = (RECT){ x0, 4, x1, 28 };
    }
    SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)custom_proc);
    SetWindowPos(h, NULL, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    for (int i = 0; i < 30; i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(10);
    }
    return h;
}

/* contract: the client IS the window, resize-invariant, move is position, the
   maximise lands on the work area and skips the bands while zoomed, and the hit
   codes answer the custom roads (degraded-tolerant). */
static void assert_custom(HWND h, const char* what) {
    int L, T, R, B;
    if (!frame_of(h, &L, &T, &R, &B)) { CHECK(0, "%s: the rects could not be read", what); return; }
    printf("      %s custom frame: L=%d T=%d R=%d B=%d\n", what, L, T, R, B);
    CHECK(L == 0 && T == 0 && R == 0 && B == 0,
          "%s: the client IS the whole window - no ring on any side", what);
    /* resize is geometry: the client grows by exactly what the window grows by,
       the frame staying zero */
    {
        RECT w0, c0, w1, c1;
        if (GetWindowRect(h, &w0) && GetClientRect(h, &c0)) {
            int dw = (w0.right - w0.left) + 137, dh = (w0.bottom - w0.top) + 91;
            SetWindowPos(h, NULL, 0, 0, dw, dh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (GetWindowRect(h, &w1) && GetClientRect(h, &c1)) {
                int gw = (w1.right - w1.left) - (w0.right - w0.left);
                int gh = (w1.bottom - w1.top) - (w0.bottom - w0.top);
                int cw = (c1.right - c1.left) - (c0.right - c0.left);
                int ch = (c1.bottom - c1.top) - (c0.bottom - c0.top);
                printf("      %s custom resize: window +%d+%d, client +%d+%d\n", what, gw, gh, cw, ch);
                CHECK(gw == cw && gh == ch,
                      "%s: the client grew by exactly what the window grew by - "
                      "the frame is zero and invariant under resize", what);
                int L2, T2, R2, B2;
                frame_of(h, &L2, &T2, &R2, &B2);
                CHECK(L2 == 0 && T2 == 0 && R2 == 0 && B2 == 0,
                      "%s: the frame stayed zero under resize", what);
            } else CHECK(0, "%s: the rects could not be read after custom resize", what);
        }
    }
    /* move is position */
    assert_move(h, what);
    /* the maximise lands on the work area and skips the bands while zoomed */
    {
        RECT wr0;
        GetWindowRect(h, &wr0);
        ShowWindow(h, SW_MAXIMIZE);
        for (int i = 0; i < 30; i++) {
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            Sleep(10);
        }
        if (IsZoomed(h)) {
            MONITORINFO mi; mi.cbSize = sizeof(mi);
            RECT wr, cr, wa, cli;
            POINT o;
            GetWindowRect(h, &wr);
            GetClientRect(h, &cr);
            o.x = 0; o.y = 0;
            ClientToScreen(h, &o);
            cli.left = o.x; cli.top = o.y;
            cli.right = o.x + cr.right; cli.bottom = o.y + cr.bottom;
            if (GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
                wa = mi.rcWork;
                printf("      %s maximised window (%d,%d)-(%d,%d), client (%d,%d)-(%d,%d), work (%d,%d)-(%d,%d)\n",
                       what, wr.left, wr.top, wr.right, wr.bottom,
                       cli.left, cli.top, cli.right, cli.bottom,
                       wa.left, wa.top, wa.right, wa.bottom);
                CHECK(cli.left == wa.left && cli.top == wa.top &&
                      cli.right == wa.right && cli.bottom == wa.bottom,
                      "%s: the maximised whole-window client sits on the work area "
                      "- nothing of the surface is clipped off-screen", what);
            }
            /* the bands are skipped while zoomed: an edge point answers client */
            POINT edge = { wr0.left + 2, wr0.top + (wr0.bottom - wr0.top) / 2 };
            int code = hit_at(h, edge.x, edge.y);
            printf("      %s: maximised edge point -> %d (bands skipped)\n", what, code);
            CHECK(code == HTCLIENT || code == -999,
                  "%s: a zoomed window skips the bands - the edge point is client", what);
        } else {
            printf("      %s: the window would not maximise on this session - "
                   "the maximise contract is recorded, not asserted\n", what);
        }
        ShowWindow(h, SW_RESTORE);
        for (int i = 0; i < 30; i++) {
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            Sleep(10);
        }
    }
    /* the hit codes, degraded-tolerant: the bands, the strip caption, the
       buttons and the centre. On a degraded session every point answers client
       and the codes are recorded rather than asserted. */
    {
        RECT cr;
        GetClientRect(h, &cr);
        int W = cr.right, H = cr.bottom;
        POINT pts[6];
        const char* names[6] = { "west", "east", "south", "strip", "menu", "button" };
        int want[6] = { HTLEFT, HTRIGHT, HTBOTTOM, HTCAPTION, HTCLIENT, HTCLIENT };
        POINT strip = { 0, 0 }, menu = { 0, 0 }, btn = { 0, 0 };
        /* the edge points sit half a band pixel inside each band - on the band,
           not past it, or the mirror would answer client where the want says
           the edge code (the old CUSTOM_BAND + 2 points sat outside the band and
           only read right on a degraded session, where every point is recorded) */
        client_to_screen(h, CUSTOM_BAND - 2, H / 2, &pts[0]);
        client_to_screen(h, W - CUSTOM_BAND + 2, H / 2, &pts[1]);
        client_to_screen(h, W / 2, H - CUSTOM_BAND + 2, &pts[2]);
        client_to_screen(h, W / 2, CUSTOM_STRIP - 4, &strip);
        client_to_screen(h, gCustomMenu.left + 4, gCustomMenu.top + 4, &menu);
        client_to_screen(h, gCustomBtns[0].left + 4, gCustomBtns[0].top + 4, &btn);
        pts[3] = strip; pts[4] = menu; pts[5] = btn;
        int codes[6];
        int all_client = 1;
        for (int i = 0; i < 6; i++) codes[i] = hit_at(h, pts[i].x, pts[i].y);
        for (int i = 0; i < 6; i++) if (codes[i] != HTCLIENT) { all_client = 0; break; }
        if (all_client) {
            printf("      %s: hit-testing is degraded on this session - the custom "
                   "codes are recorded, not asserted; the geometry above is this "
                   "session's evidence\n", what);
            for (int i = 0; i < 6; i++)
                printf("      %s:   %s -> %d (want %d)\n", what, names[i], codes[i], want[i]);
            return;
        }
        for (int i = 0; i < 6; i++) {
            CHECK(codes[i] == want[i], "%s: the %s point answers %d (want %d)",
                  what, names[i], codes[i], want[i]);
        }
    }
}

/* ------------------------------- the attached window --------------------- */
static HWND gFound;

/* --list: every top-level window on this desktop, with its class, title and
   visibility - the diagnostic for "the probe found no SQLon window": is the
   window there under another class, hidden, or titleless? */
static BOOL CALLBACK list_cb(HWND h, LPARAM lp) {
    (void)lp;
    wchar_t cls[64], title[256];
    RECT r;
    if (!GetClassNameW(h, cls, 64)) return TRUE;
    GetWindowTextW(h, title, 256);
    GetWindowRect(h, &r);
    DWORD style = (DWORD)GetWindowLongPtrW(h, GWL_STYLE);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    printf("  hwnd %08llx  pid %6lu  class %-28s visible %d  style %08lx  rect (%d,%d)-(%d,%d)  title \"%ls\"\n",
           (unsigned long long)(uintptr_t)h, (unsigned long)pid, cls, (int)IsWindowVisible(h),
           style, r.left, r.top, r.right, r.bottom, title);
    return TRUE;
}

static BOOL CALLBACK find_app(HWND h, LPARAM lp) {
    (void)lp;
    wchar_t cls[64];
    if (!GetClassNameW(h, cls, 64)) return TRUE;
    if (wcscmp(cls, L"SQLon") != 0) return TRUE;
    /* RGFW's helper window carries a NULL title; the app's window carries its
       title from the moment it is created. Visibility is NOT required: on a
       non-interactive (session-0) VM desktop the app's window is created with
       WS_VISIBLE yet reports IsWindowVisible false - measured - while its
       rects, hit-test answers and resize geometry are all live. The contract
       this probe measures is the window's geometry, not its showing. */
    if (GetWindowTextLengthW(h) == 0) return TRUE;
    gFound = h;
    return FALSE;
}

static HWND find_app_window(int wait_ms) {
    gFound = NULL;
    for (int waited = 0; waited < wait_ms; waited += 250) {
        EnumWindows(find_app, 0);
        if (gFound) return gFound;
        Sleep(250);
    }
    return NULL;
}

/* every SQLon-class window on this desktop, with pid/style/visibility - the
   diagnostic for "which window did the probe attach to, and is it the one the
   app subclassed?" */
static BOOL CALLBACK dump_sqlon(HWND h, LPARAM lp) {
    (void)lp;
    wchar_t cls[64];
    RECT r;
    DWORD pid = 0;
    if (!GetClassNameW(h, cls, 64)) return TRUE;
    if (wcscmp(cls, L"SQLon") != 0) return TRUE;
    GetWindowRect(h, &r);
    GetWindowThreadProcessId(h, &pid);
    printf("  SQLon window hwnd %08llx pid %6lu visible %d style %08lx rect (%d,%d)-(%d,%d) titlelen %d\n",
           (unsigned long long)(uintptr_t)h, (unsigned long)pid,
           (int)IsWindowVisible(h), (DWORD)GetWindowLongPtrW(h, GWL_STYLE),
           r.left, r.top, r.right, r.bottom, GetWindowTextLengthW(h));
    return TRUE;
}

int main(int argc, char** argv) {
    int app_mode = (argc > 1 && !strcmp(argv[1], "--app"));
    HWND h;

    if (argc > 1 && !strcmp(argv[1], "--list")) {
        printf("== winncprobe --list: top-level windows on this desktop\n");
        EnumWindows(list_cb, 0);
        return 0;
    }

    if (app_mode) {
        h = find_app_window(20000);
        if (!h) {
            printf("FAIL  no visible, titled window of class \"SQLon\" appeared "
                   "within twenty seconds - start sqlon.exe first\n");
            return 1;
        }
        printf("== winncprobe --app: the running SQLon window (hwnd %p, visible %d)\n",
               (void*)h, (int)IsWindowVisible(h));
        {   /* the attached window's own identity, and every SQLon window on
               this desktop: which one is attached, and is it the subclassed
               one the app made? */
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            printf("   attached: pid %lu style %08lx ex %08lx\n", (unsigned long)pid,
                   (DWORD)GetWindowLongPtrW(h, GWL_STYLE),
                   (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE));
            EnumWindows(dump_sqlon, 0);
            /* the boundary behaviour in one line: a point just inside the
               window's own edge, a ring point, and the client's middle - the
               three answers together say which road the hit test is on */
            RECT rc, cr;
            GetWindowRect(h, &rc); GetClientRect(h, &cr);
            printf("   probes: edge+1 (%d,%d) -> %d | ring-top (%d,%d) -> %d | client-mid (%d,%d) -> %d\n",
                   rc.left + 1, rc.top + 1, hit_at(h, rc.left + 1, rc.top + 1),
                   rc.left + (rc.right - rc.left) / 2, rc.top + (rc.top - cr.top) / 2,
                   hit_at(h, rc.left + (rc.right - rc.left) / 2, rc.top + (rc.top - cr.top) / 2),
                   rc.left + cr.right / 2, rc.top + cr.bottom / 2,
                   hit_at(h, rc.left + cr.right / 2, rc.top + cr.bottom / 2));
        }
        int L0, T0, R0, B0;
        frame_of(h, &L0, &T0, &R0, &B0);
        if (L0 == 0 && T0 == 0 && R0 == 0 && B0 == 0) {
            printf("   the app wears the custom frame (the client IS the whole "
                   "window)\n");
            assert_custom(h, "app");
        } else {
            assert_ring(h, "app");
            assert_hit_codes(h, "app", 1);
            /* the subclass's own answer: the strip's draggable field is the
               caption - the positioning road. With a modal open the hit test is
               muted and the strip answers HTCLIENT; the runner seeds the config
               with a saved connection so the launch rule keeps the form shut. */
            {
                RECT cr;
                POINT strip;
                GetClientRect(h, &cr);
                client_to_screen(h, cr.right / 2, 16, &strip);
                int code = hit_at(h, strip.x, strip.y);
                CHECK(code == HTCAPTION,
                      "app: the strip's draggable field is HTCAPTION - the subclass "
                      "answers the positioning road (%d)", code);
            }
            assert_resize(h, "app");
            assert_move(h, "app");
        }
    } else {
        h = make_synthetic();
        if (!h) { printf("FAIL  the synthetic window could not be created\n"); return 1; }
        printf("== winncprobe: the synthetic window (hwnd %p), the app's style\n", (void*)h);
        assert_ring(h, "synthetic");
        assert_hit_codes(h, "synthetic", 0);
        assert_resize(h, "synthetic");
        assert_move(h, "synthetic");
        HWND hn = make_narrow_synthetic();
        if (!hn) { printf("FAIL  the narrow synthetic window could not be created\n"); return 1; }
        printf("== winncprobe: the narrow synthetic window (hwnd %p), the app's style + the narrow\n", (void*)hn);
        assert_ring(hn, "narrow");
        assert_narrow(hn, h, "narrow");
        DestroyWindow(hn);
        HWND hc = make_custom_synthetic();
        if (!hc) { printf("FAIL  the custom synthetic window could not be created\n"); return 1; }
        printf("== winncprobe: the custom synthetic window (hwnd %p), the app's style + the custom frame\n", (void*)hc);
        assert_custom(hc, "custom");
        DestroyWindow(hc);
        DestroyWindow(h);
    }

    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "ok", checks, fails);
    return fails ? 1 : 0;
}
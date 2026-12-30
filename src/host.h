/*
SQLon - host.h
The part every build shares: load the GL entry points, bring up the renderer,
bake the fonts, load the icon sheet, take screenshots, tell the time. Exactly
one translation unit must define SQLO_HOST_IMPL before including this. The
desktop and headless hosts differ only in where events come from and which
framebuffer is the render target - everything else lives here so the two builds
cannot drift apart.
*/
#ifndef SQLO_HOST_H
#define SQLO_HOST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>       /* OPENFILENAMEW, GetOpenFileNameW, GetSaveFileNameW */
#include <shellapi.h>      /* CommandLineToArgvW: the command line as UTF-16 */
#else
#include <time.h>
#include <errno.h>
#include <unistd.h>     /* getcwd, for naming a relative path in full */
#include <sys/stat.h>   /* mkdir, for the folder this program's own state lives in */
#endif

#include "ng_common.h"    /* path names are string work, not OS work */
#include "ng_config.h"
#include "ng_gl.h"
#include "ng_gpu.h"
#include "ng_text.h"
#include "ng_res.h"

typedef struct sqlo_host {
    ng_gl      gl;
    ng_gpu     gpu;
    ng_text    txt;
    ng_sprites spr;
    ng_sprites logo;           /* the titlebar's app icon: one full-colour cell */
    ng_fbo     fbo;
    int          hasFbo;
    int          pxW, pxH;          /* size of the current render target  */
    float        scale;             /* device pixels per logical pixel    */
    const char*  renderer;          /* backend renderer string, for the log  */
} sqlo_host;

/* getproc is eglGetProcAddress / wglGetProcAddress wrapped - see the hosts */
NG_MAYBE_UNUSED static int  sqlo_host_init(sqlo_host* h, ng_gl_getproc getproc,
                                             char* err, int errSz, float scale);
/* the monitor changed how many pixels an inch is (or the window moved to one that
   did). The glyph atlas is the only thing that baked that number in, so it is the
   one thing that gets baked again. */
NG_MAYBE_UNUSED static int  sqlo_host_rescale(sqlo_host* h, float scale);
NG_MAYBE_UNUSED static void sqlo_host_free(sqlo_host* h);
/* point the renderer at a framebuffer (0 = the window's back buffer) */
NG_MAYBE_UNUSED static void sqlo_host_begin(sqlo_host* h, unsigned int fbo,
                                              int pxW, int pxH, float scale);

/* The path and file layer - dat_utf8_*, dat_path_*, dat_file_open/write/read,
   dat_config_dir/file, dat_dir_make - lives in libs/data/dat_platform.h now:
   the data layer needs it and must not reach up into this file for it.
   host.h includes dat_platform.h, so everything below and every caller of this
   header see the same functions; the UTF-8-at-one-boundary rule the old block
   spelled out is documented there. */
#include "dat_platform.h"

/* Put a FreeTDS configuration file at `path`, containing `text`, and point the
   library at it with FREETDSCONF - unless FREETDSCONF is already set, in which
   case the file is left alone entirely. 0 done, 1 left alone, -1 failed.
   The words come from the caller because what they say is a database question
   (libs/data/dat_db.h owns them); this is the part that touches a folder. */
NG_MAYBE_UNUSED static int sqlo_tds_conf_prepare(const char* path, const char* text, int len);
/* Ask the operating system for a path. SQLO_HOST_NATIVE_PICK is defined by the
   interactive build only. Returns 1 and fills `io` when the user chose a path,
   0 when they backed out of a dialog that was there, -1 when this build has no
   shell to ask - in which case the UI falls back to the path box it draws
   itself, the same one the screenshot session exercises. The UI layer never
   asks which OS it is on. */
#define SQLO_PICK_SAVE 0
#define SQLO_PICK_OPEN 1
/* An open, but the thing asked for is a database file. The distinction is the
   dialog's filter: a picker that lists only .sql files hides the .db file the
   person is pointing at, which is worse than not offering the picker. */
#define SQLO_PICK_DB   2
/* A save, but the thing asked for is a database file: the save dialog with the
   database's own filter and default extension, for the Connect form's "New
   File" half. The query save above keeps the .sql filter and the .sql default;
   a name typed without a dot is given the extension of the thing being saved. */
#define SQLO_PICK_DB_SAVE 3
/* The harness' stand-in for the shell's dialog. When it is set, sqlo_path_pick
   calls it instead of asking the operating system, and the value it returns is
   the value the UI sees; the mode it is called with records which question the
   UI asked. The headless build sets it to walk the picker's half of the Connect
   form without a shell - the name the scripted dialog answers is the name the
   shell's would be, through the same function. The desktop build never sets it:
   there the shell's dialog is the only picker. NULL by default. */
NG_MAYBE_UNUSED static int (*sqlo_path_pick_hook)(int mode, const char* title,
                                                  const char* defPath, char* io, int n);
NG_MAYBE_UNUSED static int   sqlo_path_pick(int mode, const char* title,
                                              const char* defPath, char* io, int n);
/* The process arguments, as UTF-8, held in `store` with `out` pointing at them.
   On Windows main() is handed the ANSI code page, which is not what a path is
   anywhere else in this program: the file layer opens UTF-16 and the dialogs
   answer in UTF-16, so a name with anything outside ASCII in it would arrive as
   bytes naming a different file - or none. The wide command line is the only
   form that agrees with both, so argv is re-read from there. An argument too
   long for the buffer is a refusal, not a truncation. Elsewhere the shell's bytes
   are already UTF-8 and are handed straight back. Returns the argument count, or
   -1 when they do not fit. */
#define SQLO_ARGV_MAX 24
NG_MAYBE_UNUSED static int sqlo_host_argv(int argc, char** argv,
                                            char (*store)[NG_PATH_MAX],
                                            char** out, int maxArg);
/* read the current target back and write a PNG; 0 = ok */
NG_MAYBE_UNUSED static int  sqlo_host_shot(sqlo_host* h, const char* path);
/* the same, into a rectangle of the target (the X11 input test compares crops)
   and through the host's own file open, so a path with characters outside the
   ANSI code page is a writable path */
NG_MAYBE_UNUSED static int  sqlo_host_shot_rect(sqlo_host* h, const char* path,
                                                  int x, int y, int w, int hh);
/* Read the same rectangle back and hash it instead of writing it. A program that is
   asked to photograph its own window at a moment someone else chose needs a way to
   say "and nothing has changed since then": the moment is the hash stopping, not the
   clock running out. */
NG_MAYBE_UNUSED static int  sqlo_host_hash_rect(sqlo_host* h, unsigned long long* out,
                                                  int x, int y, int w, int hh);

#ifdef SQLO_HOST_IMPL
#ifndef SQLO_HOST_IMPL_DONE
#define SQLO_HOST_IMPL_DONE

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

/* stb's whole-file entry point opens the path in text mode on Windows - a PNG
   read back that way has CRLF where the format says LF - and it takes a narrow
   path, which the C library there reads as the ANSI code page. Both problems go
   away by writing through a FILE* from dat_file_open. */
static void sqlo_stb_write_file(void* ctx, void* data, int size) {
    if (size > 0) fwrite(data, 1, (size_t)size, (FILE*)ctx);
}

/* ------------------------------------------------------------------ time -- */
/* Two clocks, deliberately. ng_real_ms() is the wall clock. ng_now_ms() is
   the clock the application animates and measures itself by, and a test harness
   can hand it a virtual one with ng_set_clock(). Without that the headless
   pixel hashes would depend on how long a query happened to take: the status
   bar prints "executed in N ms" straight into the screenshot. */
static double (*sqlo_clock_hook)(void);

void ng_set_clock(double (*fn)(void)) { sqlo_clock_hook = fn; }

double ng_real_ms(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int inited = 0;
    LARGE_INTEGER t;
    if (!inited) { QueryPerformanceFrequency(&freq); inited = 1; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

double ng_now_ms(void) { return sqlo_clock_hook ? sqlo_clock_hook() : ng_real_ms(); }

/* One PNG, written through the same file open as everything else. A caller that
   has no GL target to read back (a test, a tool) still gets a real file. */
int sqlo_tds_conf_prepare(const char* path, const char* text, int len) {
    if (!path || !path[0] || !text || len <= 0) return -1;
    const char* have = getenv("FREETDSCONF");
    /* Only a variable naming a *different* file is theirs. The first call sets this
       variable itself, so an unconditional "already set means leave it alone" would
       make every later call a no-op that reports it respected something - it would be
       respecting our own handiwork. */
    if (have && have[0] && strcmp(have, path)) return 1;
    /* Written only when it differs, so the file on disk is one a person can trust to
       still say what they last saw - and one that is not rewritten per connection. */
    static char buf[2048];
    int used = 0;
    /* dat_file_read answers 0 when it succeeded, so the test for "the file is not
       already what we would write" is a failed read, a different length, or
       different bytes. Written as `!dat_file_read(...)` this reads as English and
       does the opposite: it rewrites on every successful read, which is what it
       did until a read-only file made the rewrite visible. */
    if (dat_file_read(path, buf, (int)sizeof buf, &used) != 0 || used != len ||
        memcmp(buf, text, (size_t)len)) {
        if (dat_file_write(path, text, (size_t)len) != 0) return -1;
    }
#ifdef _WIN32
    char eq[NG_PATH_MAX + 16];
    snprintf(eq, sizeof eq, "FREETDSCONF=%s", path);
    if (_putenv(eq) != 0) return -1;
#else
    if (setenv("FREETDSCONF", path, 1) != 0) return -1;
#endif
    return 0;
}

int sqlo_host_argv(int argc, char** argv, char (*store)[NG_PATH_MAX],
                   char** out, int maxArg) {
#ifdef _WIN32
    (void)argc; (void)argv;
    int nw = 0;
    LPWSTR* wv = CommandLineToArgvW(GetCommandLineW(), &nw);
    if (!wv || nw < 0) return -1;
    if (nw > maxArg) { LocalFree(wv); return -1; }
    for (int i = 0; i < nw; i++) {
        if (dat_utf16_to_utf8((const unsigned short*)wv[i], store[i], NG_PATH_MAX) < 0) {
            LocalFree(wv);
            return -1;
        }
        out[i] = store[i];
    }
    LocalFree(wv);
    return nw;
#else
    (void)store;
    if (argc > maxArg) return -1;
    for (int i = 0; i < argc; i++) out[i] = argv[i];
    return argc;
#endif
}

#if defined(SQLO_HOST_NATIVE_PICK) && defined(_WIN32)
/* The shell's own Open/Save box. Flags chosen for the complaints this sort of
   dialog otherwise generates: an unknown extension is refused rather than
   silently accepted (PathNotFound), a name typed without a dot is given the
   filter's extension instead of becoming a file called "notes", the long path
   API is on so a path past MAX_PATH does not fail, and FileOkSystemFolder lets
   the handler reject a folder the user double-clicked into instead of taking it
   as an answer. pswExtraInfo carries the default name in both directions. */
int sqlo_path_pick(int mode, const char* title, const char* defPath, char* io, int n) {
    if (sqlo_path_pick_hook) return sqlo_path_pick_hook(mode, title, defPath, io, n);
    if (!io || n <= 0) return 0;
    wchar_t wp[NG_PATH_MAX], wt[64];
    static wchar_t buf[NG_PATH_MAX * 2];
    dat_utf8_to_utf16(title ? title : "", (unsigned short*)wt, (int)sizeof wt);
    /* OPENFILENAMEW writes the answer into the same buffer it reads the default
       from, so seeding it is how a Save dialog arrives named. */
    memset(buf, 0, sizeof(buf));
    dat_utf8_to_utf16(defPath ? defPath : "", (unsigned short*)buf, (int)sizeof buf);
    dat_utf8_to_utf16(defPath ? defPath : "", (unsigned short*)wp, (int)sizeof wp);

    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();   /* NULL is legal; the real window when
                                            the app has one, so the dialog is
                                            owned and stays in front of it */
    /* the filter belongs to the question: a query file is a .sql, a database is a
       .db, and a dialog that hides the thing being asked for is worse than no
       dialog at all. The extensions listed are the ones SQLite itself is normally
       given; "all files" stays one dropdown away either way. */
    ofn.lpstrFilter = (mode == SQLO_PICK_DB || mode == SQLO_PICK_DB_SAVE)
        ? L"Databases (*.db;*.sqlite;*.sqlite3)\0*.db;*.sqlite;*.sqlite3\0All files (*.*)\0*.*\0"
        : L"Queries (*.sql)\0*.sql\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = (DWORD)(sizeof(buf) / sizeof(buf[0]));
    { char dir[NG_PATH_MAX]; wchar_t wdir[NG_PATH_MAX];
      dat_path_dir(defPath ? defPath : "", dir, sizeof dir);
      if (dir[0]) {
          dat_utf8_to_utf16(dir, (unsigned short*)wdir, (int)sizeof wdir);
          ofn.lpstrInitialDir = wdir;
      } else ofn.lpstrInitialDir = L"."; }
    ofn.lpstrTitle = wt;
    /* only a save may finish a name that was typed without an extension; an open
       never invents a file the person did not name. The extension finished is the
       one the thing being saved is named by: a query is a .sql, a database is a
       .db. */
    ofn.lpstrDefExt = (mode == SQLO_PICK_SAVE) ? L"sql"
                   : (mode == SQLO_PICK_DB_SAVE) ? L"db" : NULL;
    ofn.Flags = OFN_EXPLORER | OFN_LONGNAMES | OFN_HIDEREADONLY | OFN_ENABLESIZING
              | OFN_PATHMUSTEXIST
              | ((mode == SQLO_PICK_SAVE || mode == SQLO_PICK_DB_SAVE)
                   ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    int ok = (mode == SQLO_PICK_SAVE || mode == SQLO_PICK_DB_SAVE)
              ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    if (!ok) return 0;
    if (dat_utf16_to_utf8(buf, io, n) <= 0)
        /* The name it chose does not fit the buffer this program holds names in -
           320 bytes of UTF-8 is a long path, but a path of three-byte characters
           gets there sooner than it looks. Handing back "1" with an empty name
           would be a picker that answered nothing. Returning -1 sends the caller
           to its own path box, the one place a name can be shortened, and that
           box is drawn by code the screenshot session runs. */
        return -1;
    return 1;
}
#else
int sqlo_path_pick(int mode, const char* title, const char* defPath, char* io, int n) {
    /* The harness may stand in for the shell even here - that is the half it
       walks: which question the UI asked, and the name it answers with. */
    if (sqlo_path_pick_hook) return sqlo_path_pick_hook(mode, title, defPath, io, n);
    (void)mode; (void)title; (void)defPath; (void)io; (void)n;
    /* No shell to ask on this build, so the caller draws its own path box - the
       one the screenshot session exercises. Returning 0 ("the user cancelled a
       dialog that was there") instead would make Open and Save As do nothing at
       all on a machine that has no shell - a bug dressed up as a platform
       difference. */
    return -1;
}
#endif

/* ------------------------------------------------------------- lifecycle -- */
int sqlo_host_init(sqlo_host* h, ng_gl_getproc getproc, char* err, int errSz, float scale) {
    memset(h, 0, sizeof(*h));
    if (err && errSz) err[0] = 0;
#ifdef SQLO_GPU_D3D11
    /* The D3D11 backend creates its own device and needs no GL entry points;
       the resolver parameter exists for signature parity and is ignored. */
    (void)getproc;
#else
    if (ng_gl_load(&h->gl, getproc)) {
        if (err && errSz) snprintf(err, errSz, "could not load the OpenGL entry points");
        return 1;
    }
#endif
    if (ng_gpu_init(&h->gpu, &h->gl)) {
        if (err && errSz) snprintf(err, errSz, "renderer init failed (shaders/buffers)");
        return 2;
    }
    h->renderer = ng_gpu_backend_name(&h->gpu);
    const ng_res* fu = ng_res_font_ui();
    const ng_res* fm = ng_res_font_mono();
    if (!fu || !fm) {
        if (err && errSz) snprintf(err, errSz, "embedded resources did not unpack: %s", ng_res_error());
        return 3;
    }
    h->scale = scale > 0 ? scale : 1.0f;
    if (ng_text_init(&h->txt, &h->gpu, h->scale, fu->data, fm->data)) {
        if (err && errSz) snprintf(err, errSz, "font atlas could not be baked");
        return 3;
    }
    if (ng_sprites_load(&h->gpu, &h->spr, h->scale)) {
        if (err && errSz) snprintf(err, errSz, "icon sheet could not be loaded");
        return 4;
    }
    /* The titlebar's mark is not a cell of the sheet: it is one full-colour
       composite at the size the titlebar draws it, so it loads as its own one-
       cell texture (and its 48 px sibling takes over where the sheet would
       hand its 2x raster). */
    if (ng_logo_load(&h->gpu, &h->logo, h->scale)) {
        if (err && errSz) snprintf(err, errSz, "titlebar logo could not be loaded");
        return 5;
    }
    /* nothing reads the font bytes or the PNG again - the atlas and the icon
       texture are ours now - so the unpacked resources go back to the heap */
    ng_res_release();
    return 0;
}
int sqlo_host_rescale(sqlo_host* h, float scale) {
    if (scale <= 0) scale = 1.0f;
    if (scale == h->scale) return 0;
    const ng_res* fu = ng_res_font_ui();
    const ng_res* fm = ng_res_font_mono();
    if (!fu || !fm) return 1;
    ng_text_free(&h->txt);
    int bad = ng_text_init(&h->txt, &h->gpu, scale, fu->data, fm->data);
    if (!bad) {
        /* The icons need the same treatment as the glyphs: a 16 px sheet is 16 texels
           whichever way the window is drawn, so a scale change that leaves them alone
           leaves the toolbar as the one stretched thing in the window. The sheet is
           decoded again from the resource, and the old texture goes with the sheet it
           came from. */
        const ng_res* ri = ng_res_icons();
        if (!ri) return 1;                       /* resources were released: nothing to reload */
        ng_sprites old = h->spr;
        bad = ng_sprites_load(&h->gpu, &h->spr, scale);
        if (!bad && old.tex) ng_gpu_drop(&h->gpu, old.tex);
        if (bad) { h->spr = old; ng_res_release(); h->scale = 1.0f; return 1; }
        /* The titlebar logo rides the same bargain: the cell that matches the
           new scale replaces the old one, and the old texture goes with it. */
        if (!ng_res_logo24()) return 1;
        ng_sprites oldLogo = h->logo;
        if (ng_logo_load(&h->gpu, &h->logo, scale)) {
            h->logo = oldLogo;
            ng_res_release(); h->scale = 1.0f; return 1;
        }
        if (oldLogo.tex) ng_gpu_drop(&h->gpu, oldLogo.tex);
    }
    ng_res_release();
    if (bad) { h->scale = 1.0f; return 1; }
    h->scale = scale;
    return 0;
}

void sqlo_host_free(sqlo_host* h) {
    ng_text_free(&h->txt);
    ng_gpu_free(&h->gpu);
}
void sqlo_host_begin(sqlo_host* h, unsigned int fbo, int pxW, int pxH, float scale) {
    h->pxW = pxW; h->pxH = pxH; h->scale = scale > 0 ? scale : 1.0f;
    ng_gpu_set_target(&h->gpu, (ng_tex)fbo, pxW, pxH, h->scale);
}

/* ---------------------------------------------------------- screenshots --- */
int sqlo_host_shot_rect(sqlo_host* h, const char* path, int x, int y, int w, int hh) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + w > h->pxW) w = h->pxW - x;
    if (y + hh > h->pxH) hh = h->pxH - y;
    if (w < 1 || hh < 1) return 1;

    size_t n = (size_t)h->pxW * (size_t)h->pxH * 4;
    unsigned char* buf = (unsigned char*)malloc(n);
    if (!buf) return 1;
    ng_gpu_flush(&h->gpu);
    ng_gpu_readback(&h->gpu, h->pxW, h->pxH, buf);

    unsigned char* sub = (unsigned char*)malloc((size_t)w * (size_t)hh * 4);
    if (!sub) { free(buf); return 1; }
    for (int r = 0; r < hh; r++)
        memcpy(sub + (size_t)r * w * 4, buf + (size_t)(y + r) * h->pxW * 4 + (size_t)x * 4, (size_t)w * 4);

    FILE* f = dat_file_open(path, "wb");
    if (!f) { free(sub); free(buf); return 1; }
    stbi_write_png_to_func(sqlo_stb_write_file, f, w, hh, 4, sub, w * 4);
    int err = ferror(f);
    if (fclose(f)) err = 1;
    free(sub); free(buf);
    return err;
}

int sqlo_host_hash_rect(sqlo_host* h, unsigned long long* out, int x, int y, int w, int hh) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + w > h->pxW) w = h->pxW - x;
    if (y + hh > h->pxH) hh = h->pxH - y;
    if (w < 1 || hh < 1) return 1;

    size_t n = (size_t)h->pxW * (size_t)h->pxH * 4;
    unsigned char* buf = (unsigned char*)malloc(n);
    if (!buf) return 1;
    ng_gpu_flush(&h->gpu);
    ng_gpu_readback(&h->gpu, h->pxW, h->pxH, buf);

    /* FNV-1a over the rows of the rectangle: the same picture, the same number.
       Not a checksum of anything the program wrote; only a way of asking two
       frames the same question. unsigned long long, deliberately: `unsigned
       long` is 64 bits here and 32 bits under MinGW, and the 64-bit offset basis
       and prime would have been silently cut in half over there - a different
       hash on the machine a person actually uses. */
    unsigned long long hv = 1469598103934665603ULL;
    for (int r = 0; r < hh; r++) {
        const unsigned char* row = buf + (size_t)(y + r) * h->pxW * 4 + (size_t)x * 4;
        for (size_t i = 0; i < (size_t)w * 4; i++) { hv ^= row[i]; hv *= 1099511628211ULL; }
    }
    free(buf);
    *out = hv;
    return 0;
}

int sqlo_host_shot(sqlo_host* h, const char* path) {
    return sqlo_host_shot_rect(h, path, 0, 0, h->pxW, h->pxH);
}
#endif /* SQLO_HOST_IMPL_DONE */
#endif /* SQLO_HOST_IMPL */
#endif /* SQLO_HOST_H */

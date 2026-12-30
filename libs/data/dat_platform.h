/*
SQLon - dat_platform.h
The small filesystem the data layer needs, and nothing above it: path spelling,
the one UTF-8 file open, read/write, the config folder and recursive mkdir -
extracted from src/host.h so libs/data never includes an app header (the app
sees all of it through host.h). Everything is a NG_MAYBE_UNUSED static, like
the other single-header modules: one copy per TU, no link-time dependency.

A path is UTF-8 in every build until a file is opened with it. Conversion
belongs at one boundary: the C library's file open (which reads narrow strings
as the ANSI code page) and the Windows file dialogs (UTF-16). Everything in
between keeps the same bytes.
*/
#ifndef DAT_PLATFORM_H
#define DAT_PLATFORM_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>     /* getcwd, for naming a relative path in full */
#include <sys/stat.h>   /* mkdir, for the folder this program's own state lives in */
#include <dirent.h>     /* opendir, for reading a folder's own names back */
#endif

#include "ng_config.h"     /* NG_PATH_MAX */

/* ---------------------------------------------------------------- paths --- */
NG_MAYBE_UNUSED static int dat_utf8_next(const char* s, unsigned* cp) {
    const unsigned char* p = (const unsigned char*)s;
    if (!p[0]) return 0;
    if (p[0] < 0x80) { *cp = p[0]; return 1; }
    int n = p[0] >= 0xF0 ? 4 : p[0] >= 0xE0 ? 3 : p[0] >= 0xC0 ? 2 : 0;
    if (!n) { *cp = 0xFFFD; return 1; }                 /* stray continuation byte */
    unsigned v = p[0] & (0xFFu >> (n + 1));
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        v = (v << 6) | (unsigned)(p[i] & 0x3F);
    }
    /* over-long forms, surrogates and anything past U+10FFFF become U+FFFD - the
       same answer every other decoder in the program gives */
    static const unsigned minv[5] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (v < minv[n] || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) { *cp = 0xFFFD; return 1; }
    *cp = v;
    return n;
}

NG_MAYBE_UNUSED static int dat_utf8_to_utf16(const char* s, unsigned short* w, int maxW) {
    if (!s || maxW <= 0) return 0;
    int n = 0;
    while (*s) {
        unsigned cp;
        int k = dat_utf8_next(s, &cp);
        s += k;
        if (cp <= 0xFFFF) {
            /* One unit is held back for the NUL, written even on early exit: a
               conversion that stopped early still has to end, or _wfopen keeps
               reading past the buffer and opens a longer name than asked (the test
               that caught it asked whether a clipped conversion ends). */
            if (n + 1 > maxW - 1) { w[n] = 0; return n; }
            w[n++] = (unsigned short)cp;
        } else {
            if (n + 2 > maxW - 1) { w[n] = 0; return n; }
            cp -= 0x10000;
            w[n++] = (unsigned short)(0xD800 + (cp >> 10));
            w[n++] = (unsigned short)(0xDC00 + (cp & 0x3FF));
        }
    }
    /* The terminator is written here, not left to the caller: every caller hands
       this buffer to a string reader (_wfopen, OPENFILENAMEW), and a wide buffer
       with no terminator is whatever the stack happened to hold after it. */
    w[n] = 0;
    return n;
}

NG_MAYBE_UNUSED static int dat_utf16_to_utf8(const unsigned short* w, char* s, int maxS) {
    if (!w || maxS <= 0) return 0;
    int n = 0, i = 0;
    for (;;) {
        unsigned cp = w[i];
        if (!cp) break;
        i++;
        if (cp >= 0xD800 && cp <= 0xDBFF && w[i] >= 0xDC00 && w[i] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (w[i] - 0xDC00);
            i++;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;                                /* an unpaired half stays an error */
        }
        int k = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (n + k > maxS - 1) {                         /* leave room for the NUL */
            /* Half a path names a different file, and a caller checking only the
               return value cannot tell the two apart: say it did not fit and write
               nothing usable. */
            s[0] = 0;
            return -1;
        }
        static const unsigned char lead[5] = { 0, 0, 0xC0, 0xE0, 0xF0 };
        s[n++] = (char)(lead[k] | (cp >> (6 * (k - 1))));
        for (int j = k - 2; j >= 0; j--) s[n++] = (char)(0x80 | ((cp >> (6 * j)) & 0x3F));
    }
    s[n] = 0;
    return n;
}

NG_MAYBE_UNUSED static void dat_path_dir(const char* p, char* out, int n) {
    const char* b = NULL;
    for (const char* c = p; *c; c++) if (*c == '/' || *c == '\\') b = c;
    if (!b) { out[0] = 0; return; }
    snprintf(out, n, "%.*s", (int)(b - p), p);
}

NG_MAYBE_UNUSED static void dat_path_join(const char* dir, const char* base, char* out, int n) {
#ifdef _WIN32
    const char SEP = '\\';
#else
    const char SEP = '/';
#endif
    if (!dir || !dir[0]) { snprintf(out, n, "%s", base); return; }
    int d = (int)strlen(dir);
    /* Follow the syntax the path already uses (a Windows path and a POSIX one both
       round trip through the tab title and Save dialog), falling back to the
       platform separator when the directory part gives no clue. */
    char sep = '\0';
    for (int i = 0; i < d; i++) if (dir[i] == '/' || dir[i] == '\\') sep = dir[i];
    if (!sep) sep = SEP;
    /* Every trailing separator goes, and the one after that is the separator to use:
       a dir of "/" joins as "/x.sql" rather than "//x.sql". */
    while (d > 0 && (dir[d - 1] == '/' || dir[d - 1] == '\\')) { sep = dir[d - 1]; d--; }
    while (*base == '/' || *base == '\\') base++;
    if (!d) { snprintf(out, n, "%c%s", sep, base); return; }
    snprintf(out, n, "%.*s%c%s", d, dir, sep, base);
}

/* The name a file answers to, with meaning-free punctuation removed: `build/./x`,
   `build/x` and `build/sub/../x` are one file, and on Windows `BUILD\FILES\X.SQL`
   is that file too.

   Lexical, on purpose: it asks the filesystem nothing but the working directory,
   so it answers about a file that does not exist yet (every Save) and does not
   chase symlinks - a link is the one case saying "different" about the same file,
   and that costs a second tab, not an edit.

   Returns 0 on success, -1 when the name will not fit: half a normalised path
   says "same" about two different files. */
NG_MAYBE_UNUSED static int dat_path_norm(const char* in, char* out, int n) {
    if (!in || !in[0] || !out || n < 2) return -1;
#ifdef _WIN32
    /* GetFullPathNameW is the platform's own lexical pass: prepends the working
       directory to a relative name and folds `.`/`..` without requiring the file
       to be there. */
    wchar_t wsrc[NG_PATH_MAX], wdst[NG_PATH_MAX];
    if (dat_utf8_to_utf16(in, (unsigned short*)wsrc, (int)sizeof wsrc) < 0) return -1;
    DWORD got = GetFullPathNameW(wsrc, (DWORD)(sizeof wdst / sizeof wdst[0]), wdst, NULL);
    if (!got || got >= sizeof wdst / sizeof wdst[0]) return -1;
    if (dat_utf16_to_utf8((const unsigned short*)wdst, out, n) < 0) return -1;
    /* Drop what the comparison must not keep: case (NTFS has none) and separator
       direction. Only ASCII letters are folded - the rest of Unicode's case rules
       are the filesystem's business, and failing to fold says "two files" where
       the truth may be one, which is the direction that cannot overwrite anything. */
    for (char* p = out; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
        else if (*p == '\\') *p = '/';
    }
#else
    char joined[NG_PATH_MAX * 2];
    if (in[0] == '/') {
        if ((int)strlen(in) >= (int)sizeof joined) return -1;
        snprintf(joined, sizeof joined, "%s", in);
    } else {
        char cwd[NG_PATH_MAX];
        if (!getcwd(cwd, sizeof cwd)) return -1;
        /* Refused rather than cut: snprintf would quietly drop the tail of a long
           name, and the tail says which file. */
        if ((int)strlen(cwd) + (int)strlen(in) + 2 >= (int)sizeof joined) return -1;
        snprintf(joined, sizeof joined, "%s/%s", cwd, in);
    }
    /* Walk the segments: an empty one and a `.` add nothing, `..` drops the last
       one kept (and stops at the root - the string has to keep meaning something),
       anything else is pushed. */
    char* seg[NG_PATH_MAX / 2];
    int nseg = 0;
    for (char* p = joined; *p; ) {
        while (*p == '/') p++;
        if (!*p) break;
        char* e = p;
        while (*e && *e != '/') e++;
        int sep = (*e == '/');
        *e = 0;
        if (!strcmp(p, ".")) {
            /* adds nothing */
        } else if (!strcmp(p, "..")) {
            if (nseg > 0) nseg--;       /* a .. above the root stops at the root */
        } else {
            if (nseg >= (int)(sizeof seg / sizeof seg[0])) return -1;
            seg[nseg++] = p;
        }
        if (!sep) break;
        p = e + 1;
    }
    char built[NG_PATH_MAX];
    int used = 0;
    built[used++] = '/';
    for (int i = 0; i < nseg; i++) {
        int l = (int)strlen(seg[i]);
        if (used + l + 2 >= (int)sizeof built) return -1;
        memcpy(built + used, seg[i], (size_t)l);
        used += l;
        built[used++] = '/';
    }
    while (used > 1 && built[used - 1] == '/') used--;   /* trailing separator: same file */
    built[used] = 0;
    if (used >= n) return -1;
    snprintf(out, n, "%s", built);
#endif
    /* A trailing separator names the same file - except on Windows, where
       GetFullPathNameW hands back `C:\dir\` for a drive root, and folding it would
       turn the root into `C:`, a different question. */
    int len = (int)strlen(out);
    while (len > 1 && out[len - 1] == '/' && !(len == 3 && out[1] == ':')) out[--len] = 0;
    return 0;
}

/* One file, or two? What a duplicate tab turns on: two tabs on one file mean the
   last save wins and nothing says the other went stale. A name too big for the
   buffer is answered "not the same" - a wrong "same" is the answer that loses
   somebody's work. */
NG_MAYBE_UNUSED static int dat_path_same(const char* a, const char* b) {
    char na[NG_PATH_MAX], nb[NG_PATH_MAX];
    if (!a || !a[0] || !b || !b[0]) return 0;
    if (dat_path_norm(a, na, (int)sizeof na) < 0) return 0;
    if (dat_path_norm(b, nb, (int)sizeof nb) < 0) return 0;
    return strcmp(na, nb) == 0;
}

NG_MAYBE_UNUSED static FILE* dat_file_open(const char* path, const char* mode) {
#ifdef _WIN32
    /* The C library on Windows reads a narrow path as the ANSI code page, so a name
       outside it is invisible (not mis-named). This is the one place that converts:
       everything else is UTF-8. "b" is not optional: a PNG read in text mode has
       CRLF where the format has LF, and a Windows-saved query grows a CR per newline. */
    wchar_t wp[NG_PATH_MAX];
    int nw = dat_utf8_to_utf16(path, (unsigned short*)wp, NG_PATH_MAX);
    /* A name too long to hold is not a name to open: the truncated form is a
       different file, and opening it would be a silent wrong answer. */
    if (path && path[0] && nw <= 0) return NULL;
    wchar_t wm[8];
    dat_utf8_to_utf16(mode, (unsigned short*)wm, (int)sizeof wm);
    return _wfopen(wp, wm);
#else
    return fopen(path, mode);
#endif
}

NG_MAYBE_UNUSED static int dat_file_write(const char* path, const void* data, size_t len) {
    FILE* f = dat_file_open(path, "wb");
    if (!f) return 1;
    size_t w = fwrite(data, 1, len, f);
    int err = ferror(f);
    if (fclose(f)) err = 1;
    return (w != len || err) ? 1 : 0;
}

/* Write through a temporary name and move it over the old one: a reader that
   catches the program mid-write sees either the old file or the new one, never
   half of one. Windows' rename refuses to overwrite, so the old file is taken
   away and the move retried; a move that still fails takes the temporary with
   it, leaving whatever was there before untouched. */
NG_MAYBE_UNUSED static int dat_file_replace(const char* path, const void* data, size_t len) {
    if (!path || !path[0]) return 1;
    char tmp[NG_PATH_MAX + 8];
    if ((int)strlen(path) + 5 > (int)sizeof tmp) return 1;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (dat_file_write(tmp, data, len)) return 1;
    if (rename(tmp, path) == 0) return 0;
    remove(path);
    if (rename(tmp, path) == 0) return 0;
    remove(tmp);
    return 1;
}

/* Reads at most cap-1 bytes and NUL-terminates: an over-large file is truncated,
   not refused, and the caller says so. A NUL inside the file stays a byte (used
   reports the real length; the editor counts its own length, not strlen). */
NG_MAYBE_UNUSED static int dat_file_read(const char* path, char* out, int cap, int* used) {
    if (used) *used = 0;
    if (cap <= 0) return 1;
    FILE* f = dat_file_open(path, "rb");
    if (!f) return 1;
    size_t n = fread(out, 1, (size_t)(cap - 1), f);
    int err = ferror(f);
    if (fclose(f)) err = 1;
    if (err) return 1;
    out[n] = 0;
    if (used) *used = (int)n;
    return 0;
}

/* ---------------------------------------------------------------- config --
   One folder, decided by the OS's own convention (a portable build next to a SQL
   file must not put state in the person's documents). SQLO_CONFIG_DIR comes first
   on both platforms: the screenshot session writes its connection file under
   build/, so it cannot depend on - or overwrite - what the person had saved. */
#ifdef _WIN32
NG_MAYBE_UNUSED static int dat_env_utf8(const wchar_t* name, char* out, int n) {
    wchar_t w[512];
    DWORD got = GetEnvironmentVariableW(name, w, (DWORD)(sizeof w / sizeof w[0]) - 1);
    if (!got || got >= (DWORD)(sizeof w / sizeof w[0]) - 1) return -1;
    return dat_utf16_to_utf8((const unsigned short*)w, out, n) < 0 ? -1 : 0;
}
#else
NG_MAYBE_UNUSED static int dat_env_utf8(const char* name, char* out, int n) {
    const char* v = getenv(name);
    if (!v || !v[0]) return -1;
    if ((int)strlen(v) > n - 1) return -1;
    strcpy(out, v);
    return 0;
}
#endif

NG_MAYBE_UNUSED static int dat_copy_fit(const char* src, char* out, int n) {
    if (!src || (int)strlen(src) > n - 1) { if (out && n > 0) out[0] = 0; return -1; }
    strcpy(out, src);
    return 0;
}

NG_MAYBE_UNUSED static int dat_config_dir(char* out, int n) {
    if (!out || n <= 0) return -1;
    out[0] = 0;
    char base[NG_PATH_MAX];
#ifdef _WIN32
    if (dat_env_utf8(L"SQLO_CONFIG_DIR", base, (int)sizeof base) == 0) return dat_copy_fit(base, out, n);
    if (dat_env_utf8(L"APPDATA", base, (int)sizeof base) == 0) {
        dat_path_join(base, "SQLon", out, n);
        return out[0] ? 0 : -1;
    }
#else
    if (dat_env_utf8("SQLO_CONFIG_DIR", base, (int)sizeof base) == 0) return dat_copy_fit(base, out, n);
    if (dat_env_utf8("XDG_CONFIG_HOME", base, (int)sizeof base) == 0) {
        dat_path_join(base, "sqlon", out, n);
        return out[0] ? 0 : -1;
    }
    if (dat_env_utf8("HOME", base, (int)sizeof base) == 0) {
        char cfg[NG_PATH_MAX];
        dat_path_join(base, ".config", cfg, (int)sizeof cfg);
        dat_path_join(cfg, "sqlon", out, n);
        return out[0] ? 0 : -1;
    }
#endif
    return -1;
}

NG_MAYBE_UNUSED static int dat_config_file(char* out, int n, const char* leaf) {
    if (!out || n <= 0) return -1;
    out[0] = 0;
    char dir[NG_PATH_MAX];
    if (dat_config_dir(dir, (int)sizeof dir) != 0) return -1;
    if ((int)strlen(dir) + (int)strlen(leaf ? leaf : "") + 2 > n) return -1;
    dat_path_join(dir, leaf ? leaf : "", out, n);
    return out[0] ? 0 : -1;
}

/* Try the leaf; walk up the tree only if that failed (the common case is one
   syscall; recursion is bounded by path depth). EEXIST is success - the caller
   wants the folder there, not to be the one that put it there. */
NG_MAYBE_UNUSED static int dat_dir_make_one(const char* path) {
#ifdef _WIN32
    wchar_t wp[NG_PATH_MAX];
    if (dat_utf8_to_utf16(path, (unsigned short*)wp, NG_PATH_MAX) <= 0) return -1;
    if (CreateDirectoryW(wp, NULL)) return 0;
    return (GetLastError() == ERROR_ALREADY_EXISTS) ? 0 : -1;
#else
    if (mkdir(path, 0700) == 0) return 0;      /* 0700: it holds server addresses */
    return (errno == EEXIST) ? 0 : -1;
#endif
}

NG_MAYBE_UNUSED static int dat_dir_make(const char* path) {
    if (!path || !path[0]) return -1;
    if (dat_dir_make_one(path) == 0) return 0;
    char parent[NG_PATH_MAX];
    dat_path_dir(path, parent, (int)sizeof parent);
    if (!parent[0] || !strcmp(parent, path)) return -1;
    if (dat_dir_make(parent) != 0) return -1;
    return dat_dir_make_one(path);
}

/* The names of the entries in a folder - "." and ".." left out - up to `max` of
   them, in the filesystem's own order; a caller that needs an order sorts. Names
   are copied in full or not at all (a name that does not fit is left out), and
   *nout holds how many were given back. 0 on success, -1 when the folder is not
   there or cannot be listed. */
NG_MAYBE_UNUSED static int dat_dir_scan(const char* dir, char names[][NG_PATH_MAX],
                                        int max, int* nout)
{
    if (nout) *nout = 0;
    if (!dir || !dir[0] || max <= 0) return -1;
    int n = 0;
#ifdef _WIN32
    wchar_t wp[NG_PATH_MAX + 8];
    if (dat_utf8_to_utf16(dir, (unsigned short*)wp, NG_PATH_MAX) <= 0) return -1;
    wchar_t* star = wcsncat(wp, L"\\*", (sizeof wp / sizeof wp[0]) - (wcslen(wp) + 1));
    if (!star) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wp, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (n >= max) continue;
        if (dat_utf16_to_utf8((const unsigned short*)fd.cFileName,
                              names[n], NG_PATH_MAX) < 0) continue;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(dir);
    if (!d) return -1;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n >= max) break;
        snprintf(names[n], NG_PATH_MAX, "%s", e->d_name);
        n++;
    }
    closedir(d);
#endif
    if (nout) *nout = n;
    return 0;
}

#endif /* DAT_PLATFORM_H */

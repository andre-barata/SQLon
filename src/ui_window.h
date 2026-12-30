/*
SQLon - ui_window.h
The remembered window: its last position, its size, and the two splitter
positions (the object explorer's width and the results panel's height), kept
in one plain-text file in the config directory - `window.ini`, resolved the
way connections.ini is (`SQLO_CONFIG_DIR` first on both platforms), in the
same key=value format with a header comment, and written through the same
temporary-name-and-rename move (dat_file_replace), so a reader that catches
the program mid-write sees either the old file or the new one, never half of
one. Everything here is pure (record in memory, string in/out) except
ui_win_load/ui_win_save, which go through dat_file_read/dat_file_replace like
every other path - making the round trip, the caps and the validation rules
testable without a window.

The desktop host owns the two ends of this: it reads the record before the
first layout and writes it when a window drag, a resize or a splitter drag
ends and when the app quits (see main_desktop.c). The headless harness has no
window and never touches the file, so the screenshot session is unaffected.

Units: every number in the record is in LOGICAL pixels - the units the layout
works in and the units `--width`/`--height` name - never device pixels. The
host converts at the two boundaries (the window system's screen pixels out,
the monitor's scale back in), and ui_win_clamp validates against the work
area in the same logical units. A record from a session on a differently
scaled display is therefore the same window at the same size in the units the
person means, which is the reason the file holds logical pixels and not raw
device pixels.
*/
#ifndef UI_WINDOW_H
#define UI_WINDOW_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ng_config.h"
#include "dat_platform.h"

/* The whole file, read at once. Seven keys and a header comment; a kilobyte
   is twice what the format can need, and a file bigger than this is not a
   window record. */
#define NG_WIN_FILE_MAX   1024

/* The floor a remembered size must clear: the one ui_resize itself enforces
   (a report below it is rejected, and the splits wait - test/test_resize.c is
   that contract). A remembered window smaller than the program may ever draw
   is not a window, so the record is dropped and the defaults answer. */
#define NG_WIN_MIN_W      200
#define NG_WIN_MIN_H      200

/* The record. `haveRect` says the four position/size keys were all present
   and readable; `haveSplits` says the two splitter keys were. Each half is
   independent: a file may remember the splits and forget the rect (or the
   reverse), and the host applies whichever halves are there. x and y may be
   negative - a second monitor to the left or above the primary is a real
   place windows live. */
typedef struct {
    int haveRect;
    int x, y, w, h;          /* logical px; x,y are screen coordinates      */
    int haveSplits;
    int explorerW;           /* the vertical splitter: the explorer's width */
    int resultsH;            /* the horizontal splitter: the results height */
    int resultsSet;          /* 1 = the results splitter was dragged; 0 =
                                the proportional default ui_resize derives */
} ui_winrec;

/* The file's whole text: a header comment, then the keys the record holds.
   A record without a rect writes no position/size keys, a record without
   splits writes no splitter keys - the file says only what was remembered.
   Returns the byte count, or -1 when the text does not fit `cap` (the write
   then refuses and the old file stays, the way dat_conn_save does). */
NG_MAYBE_UNUSED static int ui_win_serialize(const ui_winrec* r, char* out, int cap) {
    if (!r || cap <= 0) return -1;
    const char* head =
                  "# SQLon window state: the last position, size and the two splitter\n"
                  "# positions. Written when a window drag, a resize or a splitter drag ends\n"
                  "# and when the app quits; read back on startup. A missing or unreadable\n"
                  "# file is normal (a first run has none) and is ignored: the window opens\n"
                  "# where it would have anyway. All numbers are logical pixels.\n";
    int need = (int)strlen(head);
    if (r->haveRect)   need += 60;                 /* the four rect keys, worst case */
    if (r->haveSplits) need += 60;                 /* the three splitter keys        */
    if (need > cap) return -1;
    int n = snprintf(out, (size_t)cap, "%s\n[window]\n", head);
    if (n < 0 || n >= cap) return -1;
    if (r->haveRect) {
        n += snprintf(out + n, (size_t)(cap - n), "x=%d\ny=%d\nw=%d\nh=%d\n",
                      r->x, r->y, r->w, r->h);
        if (n < 0 || n >= cap) return -1;          /* a truncated line, refused */
    }
    if (r->haveSplits) {
        n += snprintf(out + n, (size_t)(cap - n), "explorerW=%d\nresultsH=%d\nresultsSet=%d\n",
                      r->explorerW, r->resultsH, r->resultsSet ? 1 : 0);
        if (n < 0 || n >= cap) return -1;
    }
    return n;
}

/* The file, read into the record. 0 = understood (what it understood is in
   the record's have* flags), 1 = not fully (the reason is given; the keys
   that did parse are still in the record), 2 = nothing to read. A key from a
   later version is skipped, the way the connection parser skips one; a value
   that is not a number, or a keyless line, is said out loud. A key set that
   is incomplete - a rect missing one of its four, one splitter key without
   the other - is not an error: the half simply stays unset, and the host's
   defaults answer for it, which is the silent answer a missing file gets. */
NG_MAYBE_UNUSED static int ui_win_parse(const char* text, ui_winrec* r,
                                        char* why, int whySz) {
    if (why) why[0] = 0;
    memset(r, 0, sizeof *r);
    if (!text || !text[0]) return 2;

    int rc = 0, line = 0;
    int sawX = 0, sawY = 0, sawW = 0, sawH = 0, sawEx = 0, sawRes = 0;
    const char* p = text;
    while (*p) {
        const char* e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        line++;
        char ln[128];
        if (len >= (int)sizeof ln) {          /* a line this long is not a key=value */
            rc = 1;
            if (why && !why[0])
                snprintf(why, (size_t)whySz, "line %d is longer than this program can read; it was skipped", line);
            p = e ? e + 1 : p + strlen(p);
            continue;
        }
        memcpy(ln, p, (size_t)len);
        ln[len] = 0;
        p = e ? e + 1 : p + strlen(p);
        if (len && ln[len - 1] == '\r') ln[--len] = 0;   /* written on Windows, read here */

        char* s = ln;
        while (*s == ' ' || *s == '\t') s++;
        char* t = s + strlen(s);
        while (t > s && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;
        if (!*s || *s == '#' || *s == ';') continue;
        /* the one section header this file has; any other header is a keyless
           line and falls to the refusal below, like every other malformed line */
        if (!strncmp(s, "[window]", 8)) continue;

        char* eq = strchr(s, '=');
        if (!eq) {
            rc = 1;
            if (why && !why[0])
                snprintf(why, (size_t)whySz, "line %d is not a %s pair; it was skipped", line, "key=value");
            continue;
        }
        *eq = 0;
        const char* key = s;
        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        t = val + strlen(val);
        while (t > val && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;

        char* end = 0;
        long v = strtol(val, &end, 10);
        if (end == val || *end) {
            rc = 1;
            if (why && !why[0])
                snprintf(why, (size_t)whySz, "line %d has a %s that is not a number; it was skipped", line, key);
            continue;
        }
        if      (!strcmp(key, "x"))           { r->x = (int)v; sawX = 1; }
        else if (!strcmp(key, "y"))           { r->y = (int)v; sawY = 1; }
        else if (!strcmp(key, "w"))           { r->w = (int)v; sawW = 1; }
        else if (!strcmp(key, "h"))           { r->h = (int)v; sawH = 1; }
        else if (!strcmp(key, "explorerW"))   { r->explorerW = (int)v; sawEx = 1; }
        else if (!strcmp(key, "resultsH"))    { r->resultsH = (int)v; sawRes = 1; }
        else if (!strcmp(key, "resultsSet"))  { r->resultsSet = v == 1; }
        /* any other key is from a later version: skipped, not refused */
    }
    /* the rect is all four keys or none of it; the splits are both keys or
       neither. A half-remembered rect is a window at an unknown position -
       not a window - and the host's defaults answer for it, silently: a set
       that is not whole remembers nothing and says nothing. */
    if (sawX && sawY && sawW && sawH && r->w > 0 && r->h > 0) r->haveRect = 1;
    if (sawEx && sawRes && r->explorerW > 0 && r->resultsH > 0) r->haveSplits = 1;
    return rc;
}

/* Clamp a remembered rect into the work area, in logical pixels. Returns 0
   when the rect is now sane (and clamped), -1 when it is dropped: a size
   below the floor ui_resize itself enforces (NG_WIN_MIN_W/H - the contract
   test/test_resize.c holds), or a work area too small to hold any window.
   The position is clamped so the whole rect stays inside the work area when
   the rect fits it - a window remembered on a monitor that is gone comes
   back on the one the host asked for, fully visible. The splits are NOT
   clamped here: the host clamps them by running ui_resize, which owns their
   floors and ceilings and is tested for it. */
NG_MAYBE_UNUSED static int ui_win_clamp(ui_winrec* r, int waX, int waY, int waW, int waH) {
    if (!r || !r->haveRect) return -1;
    if (r->w < NG_WIN_MIN_W || r->h < NG_WIN_MIN_H) return -1;
    if (waW < NG_WIN_MIN_W || waH < NG_WIN_MIN_H) return -1;
    if (r->w > waW) r->w = waW;
    if (r->h > waH) r->h = waH;
    int loX = waX, hiX = waX + waW - r->w;
    int loY = waY, hiY = waY + waH - r->h;
    if (r->x < loX) r->x = loX; else if (r->x > hiX) r->x = hiX;
    if (r->y < loY) r->y = loY; else if (r->y > hiY) r->y = hiY;
    return 0;
}

/* The file, read. A missing file is not a failure (a first run has none):
   0 = understood, 1 = not (reason given), 2 = no file, -1 = unreadable -
   the four answers dat_conn_load gives, given the same way. */
NG_MAYBE_UNUSED static int ui_win_load(const char* path, ui_winrec* out,
                                       char* why, int whySz) {
    if (why) why[0] = 0;
    if (!path || !path[0]) return -1;
    char text[NG_WIN_FILE_MAX];
    int used = 0;
    int rr = dat_file_read(path, text, (int)sizeof text, &used);
    if (rr == 1) return 2;                       /* no such file */
    if (rr) return -1;                           /* there, but unreadable */
    return ui_win_parse(text, out, why, whySz);
}

/* The file, written in one piece through a temporary name and a rename: the
   next start never reads half of one. The directory is made first so it
   appears on a first run without anyone creating anything. A refusal leaves
   the previous file alone: half a window record is worse than the old one.
   The caller's buffer is checked, as dat_conn_save's is. */
NG_MAYBE_UNUSED static int ui_win_save(const char* path, const ui_winrec* r,
                                       char* text, int textCap,
                                       char* why, int whySz) {
    if (why) why[0] = 0;
    if (!path || !path[0]) { if (why) snprintf(why, (size_t)whySz, "no place to keep the window state was found"); return -1; }
    int n = ui_win_serialize(r, text, textCap);
    if (n < 0) {
        if (why) snprintf(why, (size_t)whySz, "the window record does not fit in %d bytes", textCap);
        return -1;
    }
    char dir[NG_PATH_MAX];
    dat_path_dir(path, dir, sizeof dir);
    if (dir[0] && dat_dir_make(dir) != 0) {
        if (why) snprintf(why, (size_t)whySz, "the folder for the window state could not be created: %s", dir);
        return -1;
    }
    if (dat_file_replace(path, text, (size_t)n) != 0) {
        if (why) snprintf(why, (size_t)whySz, "%s could not be written", path);
        return -1;
    }
    return 0;
}

#endif /* UI_WINDOW_H */
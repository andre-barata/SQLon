/*
SQLon - ng_common.h
Small utilities: strings, dynamic buffers, hashing, easing curves, time, undo.
Single header: define NG_COMMON_IMPL in exactly one translation unit.
*/
#ifndef NG_COMMON_H
#define NG_COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <time.h>

#include "ng_config.h"

/* ---- small helpers ------------------------------------------------------ */
#define ng_min(a,b) ((a)<(b)?(a):(b))
#define ng_max(a,b) ((a)>(b)?(a):(b))
#define ng_clamp(v,lo,hi) ((v)<(lo)?(lo):((v)>(hi)?(hi):(v)))

/* portable strdup (MSVC warns on strdup) */
NG_MAYBE_UNUSED static char* ng_strdup(const char* s) {
    size_t n = strlen(s) + 1;
    char* p = (char*)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* ---- dynamic string buffer --------------------------------------------- */
typedef struct { char* s; size_t len, cap; } ng_str;

NG_MAYBE_UNUSED static void ng_str_init(ng_str* b) { b->s = NULL; b->len = b->cap = 0; }
NG_MAYBE_UNUSED static void ng_str_free(ng_str* b) { free(b->s); ng_str_init(b); }
/* Grows the buffer to hold `need` bytes; returns 0 if the allocation failed,
   in which case the old buffer and cap are left exactly as they were. A direct
   `b->s = realloc(...)` would lose the old block on failure and leave the
   buffer NULL while cap claims room, and the next add would write through it. */
NG_MAYBE_UNUSED static int ng_str_reserve(ng_str* b, size_t need) {
    if (need <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < need) cap *= 2;
    char* p = (char*)realloc(b->s, cap);
    if (!p) return 0;
    b->s = p;
    b->cap = cap;
    return 1;
}
NG_MAYBE_UNUSED static void ng_str_clear(ng_str* b) { b->len = 0; if (b->s) b->s[0] = 0; }
NG_MAYBE_UNUSED static void ng_str_add(ng_str* b, const char* s, size_t n) {
    if (!ng_str_reserve(b, b->len + n + 1)) return;   /* OOM: keep what is there */
    memcpy(b->s + b->len, s, n);
    b->len += n; b->s[b->len] = 0;
}
NG_MAYBE_UNUSED static void ng_str_puts(ng_str* b, const char* s) { ng_str_add(b, s, strlen(s)); }
NG_MAYBE_UNUSED static void ng_str_putc(ng_str* b, char c) { ng_str_add(b, &c, 1); }
NG_MAYBE_UNUSED static void ng_str_printf(ng_str* b, const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char tmp[512];
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) ng_str_add(b, tmp, (size_t)ng_min(n, (int)sizeof(tmp) - 1));
}
NG_MAYBE_UNUSED static const char* ng_str_c(ng_str* b) { return b->s ? b->s : ""; }

/* ---- names inside paths -------------------------------------------------
   Both separators are tested because one string can cross systems: a path typed
   on Windows and read here, or a Windows path typed with forward slashes. The
   name a person recognises is what follows the last of either. */
NG_MAYBE_UNUSED static void ng_path_base(const char* p, char* out, int n) {
    const char* b = p;
    for (const char* c = p; *c; c++) if (*c == '/' || *c == '\\') b = c + 1;
    snprintf(out, n, "%s", b);
}
/* "name.sql" -> "name", and a name with no dot is left alone: a tab titled
   ".gitignore" should not end up titled ".". */
NG_MAYBE_UNUSED static void ng_stem(const char* base, char* out, int n) {
    const char* dot = NULL;
    for (const char* c = base; *c; c++) if (*c == '.') dot = c;
    int len = (int)((dot && dot > base) ? (size_t)(dot - base) : strlen(base));
    snprintf(out, n, "%.*s", len, base);
}

/* ---- text buffer with undo (the editor document / input fields) --------- */
typedef struct {
    char* s;
    size_t len, cap;
    size_t caret;         /* byte offset */
    size_t selAnchor;     /* selection anchor (caret..anchor is the selection) */
    /* undo log: snapshot of the whole document (simple, plenty for query text) */
    char** undoStack;
    int nUndo, capUndo;
    char** redoStack;
    int nRedo, capRedo;
    int undoGroup;        /* coalescing: 0 = start a new undo record */
} ng_doc;

NG_MAYBE_UNUSED static void ng_doc_init(ng_doc* d) {
    memset(d, 0, sizeof(*d));
    ng_str_reserve((ng_str*)d, 256);
    /* a failed first buffer is not fatal: a later set/insert tries again */
    if (d->s) d->s[0] = 0;
}
NG_MAYBE_UNUSED static void ng_doc_free(ng_doc* d) {
    free(d->s);
    for (int i = 0; i < d->nUndo; i++) free(d->undoStack[i]);
    free(d->undoStack);
    for (int i = 0; i < d->nRedo; i++) free(d->redoStack[i]);
    free(d->redoStack);
    memset(d, 0, sizeof(*d));
}
NG_MAYBE_UNUSED static void ng_doc_set(ng_doc* d, const char* text) {
    size_t n = strlen(text);
    if (!ng_str_reserve((ng_str*)d, n + 1)) return;   /* OOM: the old text stays */
    memcpy(d->s, text, n + 1);
    d->len = n; d->caret = n; d->selAnchor = n;
    /* the group this edit belonged to no longer exists, so the next keystroke
       has to open a new one - otherwise typing after a programmatic set is not
       undoable at all */
    d->undoGroup = 0;
    for (int i = 0; i < d->nUndo; i++) free(d->undoStack[i]);
    d->nUndo = 0;
    for (int i = 0; i < d->nRedo; i++) free(d->redoStack[i]);
    d->nRedo = 0;
}
NG_MAYBE_UNUSED static void ng_doc_push_undo(ng_doc* d) {
    if (d->nUndo >= NG_UNDO_LIMIT) {
        free(d->undoStack[0]);
        memmove(d->undoStack, d->undoStack + 1, sizeof(char*) * (size_t)(--d->nUndo));
    }
    if (d->nUndo >= d->capUndo) {
        int cap = d->capUndo ? d->capUndo * 2 : 16;
        char** grown = (char**)realloc(d->undoStack, sizeof(char*) * (size_t)cap);
        /* OOM: no room for another record. The edit this guards goes ahead
           unrecorded rather than the stack going NULL and the next keystroke
           dereferencing it - and capUndo is bumped only with the pointer. */
        if (!grown) return;
        d->undoStack = grown;
        d->capUndo = cap;
    }
    char* snap = ng_strdup(d->s);
    if (!snap) return;                   /* OOM: the same refusal as above */
    d->undoStack[d->nUndo++] = snap;
    /* a new edit invalidates the redo list - and the strings in it have to go
       with it, or every keystroke after an undo leaks one */
    for (int i = 0; i < d->nRedo; i++) free(d->redoStack[i]);
    d->nRedo = 0;
}
NG_MAYBE_UNUSED static void ng_doc_restore(ng_doc* d, char* text) {
    size_t n = strlen(text);
    /* OOM: the snapshot is dropped (leaking it would fail the sanitizer's leak
       check) and the document is left as it is */
    if (!ng_str_reserve((ng_str*)d, n + 1)) { free(text); return; }
    memcpy(d->s, text, n + 1);
    d->len = n;
    d->caret = ng_min(d->caret, n);
    d->selAnchor = ng_min(d->selAnchor, n);
    free(text);
}
NG_MAYBE_UNUSED static int ng_doc_undo(ng_doc* d) {
    if (!d->nUndo) return 0;
    if (d->nRedo >= d->capRedo) {
        int cap = d->capRedo ? d->capRedo * 2 : 16;
        char** grown = (char**)realloc(d->redoStack, sizeof(char*) * (size_t)cap);
        if (!grown) return 0;            /* OOM: the undo is refused cleanly */
        d->redoStack = grown;
        d->capRedo = cap;
    }
    char* snap = ng_strdup(d->s);
    if (!snap) return 0;                 /* OOM: nothing is popped or changed */
    d->redoStack[d->nRedo++] = snap;
    ng_doc_restore(d, d->undoStack[--d->nUndo]);
    d->undoGroup = 0;          /* typing after an undo is a new edit run */
    return 1;
}
NG_MAYBE_UNUSED static int ng_doc_redo(ng_doc* d) {
    if (!d->nRedo) return 0;
    if (d->nUndo >= d->capUndo) {
        int cap = d->capUndo ? d->capUndo * 2 : 16;
        char** grown = (char**)realloc(d->undoStack, sizeof(char*) * (size_t)cap);
        if (!grown) return 0;            /* OOM: the redo is refused cleanly */
        d->undoStack = grown;
        d->capUndo = cap;
    }
    char* snap = ng_strdup(d->s);
    if (!snap) return 0;                 /* OOM: nothing is popped or changed */
    d->undoStack[d->nUndo++] = snap;
    ng_doc_restore(d, d->redoStack[--d->nRedo]);
    d->undoGroup = 0;
    return 1;
}

/* insert text at the caret (replacing the selection) */
NG_MAYBE_UNUSED static void ng_doc_insert(ng_doc* d, const char* text, size_t n) {
    size_t lo = ng_min(d->caret, d->selAnchor), hi = ng_max(d->caret, d->selAnchor);
    size_t newLen = d->len - (hi - lo) + n;
    /* reserve before recording: an edit that OOMs is refused cleanly and
       leaves no undo record for an edit that did not happen */
    if (!ng_str_reserve((ng_str*)d, newLen + 1)) return;
    if (d->undoGroup == 0) ng_doc_push_undo(d);
    d->undoGroup = 1;
    memmove(d->s + lo + n, d->s + hi, d->len - hi + 1);
    memcpy(d->s + lo, text, n);
    d->len = newLen;
    d->caret = d->selAnchor = lo + n;
}
NG_MAYBE_UNUSED static void ng_doc_backspace(ng_doc* d) {
    size_t lo = ng_min(d->caret, d->selAnchor), hi = ng_max(d->caret, d->selAnchor);
    if (lo != hi) { ng_doc_insert(d, "", 0); return; }
    if (lo == 0) return;
    /* step back one UTF-8 sequence */
    size_t start = lo - 1;
    while (start > 0 && ((unsigned char)d->s[start] & 0xC0) == 0x80) start--;
    ng_doc_push_undo(d);
    size_t n = lo - start;
    memmove(d->s + start, d->s + lo, d->len - lo + 1);
    d->len -= n;
    d->caret = d->selAnchor = start;
    d->undoGroup = 1;
}
NG_MAYBE_UNUSED static void ng_doc_del_forward(ng_doc* d) {
    size_t lo = ng_min(d->caret, d->selAnchor), hi = ng_max(d->caret, d->selAnchor);
    if (lo != hi) { ng_doc_insert(d, "", 0); return; }
    if (hi >= d->len) return;
    size_t end = hi + 1;
    while (end < d->len && ((unsigned char)d->s[end] & 0xC0) == 0x80) end++;
    ng_doc_push_undo(d);
    memmove(d->s + hi, d->s + end, d->len - end + 1);
    d->len -= end - hi;
    d->caret = d->selAnchor = hi;
    d->undoGroup = 1;
}

/* ---- UTF-8 ------------------------------------------------------------ */
NG_MAYBE_UNUSED static int ng_u8_len(unsigned char c) { return c < 0x80 ? 1 : (c < 0xE0 ? 2 : (c < 0xF0 ? 3 : 4)); }
NG_MAYBE_UNUSED static uint32_t ng_u8_decode(const char* s, int len) {
    uint32_t cp;
    switch (len) {
        case 1: cp = (uint32_t)(s[0] & 0x7F); break;
        case 2: cp = (uint32_t)(s[0] & 0x1F); break;
        case 3: cp = (uint32_t)(s[0] & 0x0F); break;
        default: cp = (uint32_t)(s[0] & 0x07); break;
    }
    for (int i = 1; i < len; i++) cp = (cp << 6) | (uint32_t)((unsigned char)s[i] & 0x3F);
    return cp;
}
/* byte offset of the character boundary before/after i */
/* encode one codepoint as UTF-8; dst needs room for 4 bytes + NUL */
NG_MAYBE_UNUSED static int ng_u8_encode(char* dst, unsigned cp) {
    if (cp < 0x80) { dst[0] = (char)cp; dst[1] = 0; return 1; }
    if (cp < 0x800) {
        dst[0] = (char)(0xC0 | (cp >> 6)); dst[1] = (char)(0x80 | (cp & 0x3F));
        dst[2] = 0; return 2;
    }
    if (cp < 0x10000) {
        dst[0] = (char)(0xE0 | (cp >> 12)); dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[2] = (char)(0x80 | (cp & 0x3F)); dst[3] = 0; return 3;
    }
    dst[0] = (char)(0xF0 | (cp >> 18)); dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); dst[3] = (char)(0x80 | (cp & 0x3F));
    dst[4] = 0; return 4;
}
NG_MAYBE_UNUSED static int ng_abs(int v) { return v < 0 ? -v : v; }
NG_MAYBE_UNUSED static size_t ng_u8_prev(const char* s, size_t i) {
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}
/* Where the codepoint ending just before position `i` begins. ng_u8_prev takes an index
   *inside* a codepoint and walks back off its continuation bytes; hand it a position
   between codepoints (a caret) and it answers "here" - which is why left arrow and
   Backspace did nothing in every text box while Home and End, which never ask, worked. */
NG_MAYBE_UNUSED static size_t ng_u8_step_back(const char* s, size_t i) {
    return i ? ng_u8_prev(s, i - 1) : 0;
}
/* What one word of text is. The editor jumps by these with Ctrl+Left and so does
   a box in a dialog; two rules would mean Ctrl+Left meant one thing in a query
   and another thing in the path beside it. */
NG_MAYBE_UNUSED static int ng_word_is(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}
NG_MAYBE_UNUSED static size_t ng_u8_next(const char* s, size_t len, size_t i) {
    if (i >= len) return len;
    size_t n = (size_t)ng_u8_len((unsigned char)s[i]);
    return ng_min(i + n, len);
}

/* ---- case-insensitive helpers for SQL keywords ------------------------- */
NG_MAYBE_UNUSED static int ng_ci_eq(const char* a, const char* b, int n) {
    for (int i = 0; i < n; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb) return 0;
    }
    return 1;
}
/* identifier characters: note '@' is NOT included, it introduces a variable */
/* ASCII-only case folding (SQL identifiers are matched case-insensitively) */
NG_MAYBE_UNUSED static char ng_toupper_ascii(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}
NG_MAYBE_UNUSED static char ng_tolower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
NG_MAYBE_UNUSED static int ng_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '#' || (unsigned char)c >= 0x80;
}
NG_MAYBE_UNUSED static /* case-insensitive byte compare, for sorting text result columns */
int ng_icmp(const char* a, const char* b) {
    while (*a && *b) {
        char x = ng_tolower_ascii(*a), y = ng_tolower_ascii(*b);
        if (x != y) return x < y ? -1 : 1;
        a++; b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}
NG_MAYBE_UNUSED static int ng_is_digit(char c) { return c >= '0' && c <= '9'; }
NG_MAYBE_UNUSED static int ng_is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* truncate a UTF-8 string to fit maxW pixels, replacing the tail with an ellipsis */
NG_MAYBE_UNUSED static void ng_fit_text(char* dst, size_t dstSz, const char* src, int maxW,
                          float (*measure)(const char*, void*), void* mctx) {
    if (maxW <= 0) { dst[0] = 0; return; }
    if (measure(src, mctx) <= (float)maxW) { snprintf(dst, dstSz, "%s", src); return; }
    char trial[NG_LABEL_MAX * 2];
    size_t cut = strlen(src);
    while (cut > 0) {
        cut = ng_u8_prev(src, cut - 1);      /* drop the last codepoint */
        snprintf(trial, sizeof(trial), "%.*s\xe2\x80\xa6", (int)cut, src);
        if (measure(trial, mctx) <= (float)maxW) { snprintf(dst, dstSz, "%.*s", (int)dstSz - 1, trial); return; }
    }
    dst[0] = 0;
}

#endif /* NG_COMMON_H */

/* SQLon - tests for the allocation-failure paths in ng_common.h (M3): when
   a realloc fails, the buffer and the undo/redo stacks keep what they had and
   the operation is refused cleanly - no NULL pointer, no lost old block, no
   write through a cap that was never granted.

   The failure is injected by interposing malloc() and realloc() for this test
   binary: the definitions below win over libc's at link time, and when the
   test arms a failure window, allocations at or above the armed size fail.
   Everything else goes through to the real entries, found with dlsym (under
   the sanitizer build that resolves to the sanitizer's own interceptors, so
   its accounting stays correct). */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <dlfcn.h>
#include <stdlib.h>
#include "ng_common.h"
#include "ng_config.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- failure injection -------------------------------------------------- */
static void* (*real_malloc)(size_t);
static void* (*real_realloc)(void*, size_t);
static size_t oomFrom;          /* allocations at or above this size fail */
static int oomOn;

void* malloc(size_t n) {
    if (!real_malloc) real_malloc = (void* (*)(size_t))dlsym(RTLD_NEXT, "malloc");
    if (oomOn && n >= oomFrom) return NULL;
    return real_malloc ? real_malloc(n) : NULL;
}

void* realloc(void* p, size_t n) {
    if (!real_realloc) real_realloc = (void* (*)(void*, size_t))dlsym(RTLD_NEXT, "realloc");
    if (oomOn && n >= oomFrom) return NULL;
    return real_realloc ? real_realloc(p, n) : NULL;
}

static void oom_arm(size_t from) { oomFrom = from; oomOn = 1; }
static void oom_disarm(void) { oomOn = 0; }

/* ---- ng_str ------------------------------------------------------------- */
static void test_str_reserve_oom(void) {
    ng_str b; ng_str_init(&b);
    ng_str_puts(&b, "hello");                       /* buffer exists, cap 64 */
    CHECK(b.s != NULL && b.cap == 64, "buffer allocated: cap %d", (int)b.cap);

    oom_arm(64);
    CHECK(ng_str_reserve(&b, 1000) == 0, "reserve reports the failure");
    CHECK(b.s != NULL && b.cap == 64, "and leaves buffer and cap as they were");
    /* the next add must be refused, not written through a cap that was never
       granted */
    ng_str_puts(&b, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
    oom_disarm();
    CHECK(b.s != NULL, "failed realloc kept the old buffer");
    CHECK(b.cap >= b.len + 1, "cap still describes the buffer it points at");
    CHECK(!strcmp(ng_str_c(&b), "hello"), "content untouched by the refused add: %s", ng_str_c(&b));

    /* and the buffer still works afterwards */
    ng_str_puts(&b, " world");
    CHECK(!strcmp(ng_str_c(&b), "hello world"), "growth works after the failure: %s", ng_str_c(&b));
    ng_str_free(&b);
}

/* ---- ng_doc: the text buffer -------------------------------------------- */
static void test_doc_set_oom(void) {
    ng_doc d; ng_doc_init(&d);                      /* cap 256 */
    ng_doc_set(&d, "short");
    char big[600]; memset(big, 'y', sizeof big - 1); big[sizeof big - 1] = 0;
    oom_arm(256);                                   /* reserve(600) -> realloc(1024) fails */
    ng_doc_set(&d, big);
    oom_disarm();
    CHECK(!strcmp(d.s, "short"), "refused set kept the old text: %s", d.s ? d.s : "(null)");
    CHECK(d.len == 5, "len untouched: %d", (int)d.len);
    ng_doc_free(&d);
}

static void test_insert_oom(void) {
    ng_doc d; ng_doc_init(&d);
    ng_doc_set(&d, "short");
    char big[300]; memset(big, 'z', sizeof big - 1); big[sizeof big - 1] = 0;
    oom_arm(256);                                   /* reserve(305) -> realloc(512) fails */
    ng_doc_insert(&d, big, sizeof big - 1);
    oom_disarm();
    CHECK(!strcmp(d.s, "short"), "refused insert kept the text: %s", d.s ? d.s : "(null)");
    CHECK(d.len == 5 && d.nUndo == 0, "len and undo log untouched: %d %d", (int)d.len, d.nUndo);
    /* the refusal leaves the document usable */
    d.undoGroup = 0;
    ng_doc_insert(&d, "!", 1);
    CHECK(!strcmp(d.s, "short!"), "insert works after the failure: %s", d.s);
    ng_doc_free(&d);
}

/* ---- ng_doc: the undo/redo stacks ---------------------------------------- */
static void test_undo_stack_oom(void) {
    ng_doc d; ng_doc_init(&d);
    ng_doc_set(&d, "hello");
    /* 16 separate edits fill the first undo stack (capUndo 16); the 17th has
       to grow it 16 -> 32, a 256-byte realloc - the armed size */
    for (int i = 0; i < 16; i++) { d.undoGroup = 0; ng_doc_insert(&d, "x", 1); }
    CHECK(d.nUndo == 16, "16 records: %d", d.nUndo);
    oom_arm(256);
    d.undoGroup = 0;
    ng_doc_insert(&d, "y", 1);                      /* the stack growth fails */
    oom_disarm();
    CHECK(d.nUndo == 16, "refused push kept the stack count: %d", d.nUndo);
    CHECK(d.undoStack != NULL, "stack pointer survived");
    CHECK(d.capUndo == 16, "capUndo bumped only with the pointer: %d", d.capUndo);
    /* the edit itself went ahead unrecorded - that is the degradation this
       chooses; what must not happen is a NULL stack or a bumped cap */
    CHECK(d.len == 22, "text kept: %d", (int)d.len);
    /* and undo still works afterwards */
    CHECK(ng_doc_undo(&d) == 1, "undo works after the failure");
    ng_doc_free(&d);
}

/* The snapshot strdup is refused too: armed above the stack growth (which then
   succeeds), so the refusal has to come from the snapshot, and nothing may be
   popped or half-changed. (The undo/redo stacks' own growth branches cannot be
   reached from the public API for the redo stack - nUndo never exceeds capUndo
   by the time a redo can run - so the snapshot is the failure the redo path
   can actually meet.) */
static void test_snapshot_oom(void) {
    ng_doc d; ng_doc_init(&d);
    char big[301]; memset(big, 'q', sizeof big - 1); big[sizeof big - 1] = 0;
    ng_doc_set(&d, big);                            /* 300 chars, cap 512 */
    d.undoGroup = 0; ng_doc_insert(&d, "!", 1);     /* record; snapshot 301 bytes */
    oom_arm(256);                                   /* stack growth (128) passes, snapshot (302) fails */
    CHECK(ng_doc_undo(&d) == 0, "OOM refuses the undo when the snapshot cannot be made");
    oom_disarm();
    CHECK(d.nUndo == 1 && d.nRedo == 0, "nothing popped: %d %d", d.nUndo, d.nRedo);
    CHECK(d.len == 301, "text untouched: %d", (int)d.len);
    CHECK(ng_doc_undo(&d) == 1, "undo works when the allocation can be made");
    CHECK(d.len == 300, "undone: %d", (int)d.len);

    /* the same refusal on the redo side */
    oom_arm(256);
    CHECK(ng_doc_redo(&d) == 0, "OOM refuses the redo when the snapshot cannot be made");
    oom_disarm();
    CHECK(d.nRedo == 1 && d.nUndo == 0, "nothing popped: %d %d", d.nRedo, d.nUndo);
    CHECK(d.len == 300, "text untouched: %d", (int)d.len);
    CHECK(ng_doc_redo(&d) == 1, "redo works when the allocation can be made");
    CHECK(d.len == 301, "redone: %d", (int)d.len);
    ng_doc_free(&d);
}

int main(void) {
    test_str_reserve_oom();
    test_doc_set_oom();
    test_insert_oom();
    test_undo_stack_oom();
    test_snapshot_oom();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
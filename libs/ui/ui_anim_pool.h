/* SQLon - the animation pool: every ng_expand ramp running in the program, as a
   fixed-capacity set of pointer-free time windows the desktop loop's animation
   gate (ui_anim_live, src/ui_input.h) scans. The gate parks the loop whenever
   nothing is moving, so a ramp the gate does not know about is a ramp the loop
   stops drawing; every widget that starts an ng_expand ramp registers a window
   here, so the gate cannot miss one.

   An entry is a time window, not a callback: {t0, durMs, inuse}. The slot - the
   array index - is the owner's identity (slot map below); UI_ANIM_NONE is 0, so
   a fresh widget's zeroed state is an unregistered widget. A ramp that runs to
   completion expires on its own, and a surface cancelled mid-ramp stops its own
   window (ui_anim_stop / ui_anim_stop_range); ui_anim_reg takes the very stamp
   handed to ng_expand_start, so window and ramp never disagree about the start.

   ui_anim_win_q mirrors ng_expand_q operation for operation - the pool holds no
   ng_expand to hand over - and test/test_anim_pool.c sweeps the mirror so the
   two can never drift. Single-threaded, no allocator, no clock of its own: t0
   and now are host-supplied values. Capacity is the slot map - one window per
   surface that can hold a ramp. */
#ifndef UI_ANIM_POOL_H
#define UI_ANIM_POOL_H

#include <stdint.h>
#include "ng_config.h"

/* ---- the slot map ---------------------------------------------------------
   Every ramp in the program has exactly one slot. UI_ANIM_NONE is 0, so the
   zero-initialised state of a widget (a static, a memset, a fresh struct) is
   an unregistered widget - no init call has to remember to clear anything. */
#define UI_ANIM_NONE         0   /* no window: the default of a fresh widget */
#define UI_ANIM_CTX          1   /* the context menu's grow    (src/ui_misc.h)   */
#define UI_ANIM_CTX_SUB      2   /* its submenu's grow         (src/ui_misc.h)   */
#define UI_ANIM_TREE         3   /* the explorer's reveal      (src/ui_misc.h)   */
#define UI_ANIM_MODAL        4   /* the dialog's grow-from-centre (src/ui_modal.h,
                                    src/ui_action.h - every opener and the path
                                    box, which seeds its own ramp)               */
#define UI_ANIM_VM_DROP      5   /* the menu bar's dropdown    (src/ui_misc.h;
                                    one at a time by ui_open_menu's rule)        */
#define UI_ANIM_COMBO_TOOLDB 6   /* the toolbar's database list (src/ui_misc.h,
                                    through ui_combo.animSlot)                   */
#define UI_ANIM_COMBO_DBC    7   /* the connect form's database box (src/ui_conn.h,
                                    through ui_combo.animSlot)                   */
#define UI_ANIM_SEG_C0       8   /* the connect form's four pills (src/ui_conn.h;
                                    the height ramp rides one of these slots)    */
#define UI_ANIM_SEG_C1       9
#define UI_ANIM_SEG_C2       10
#define UI_ANIM_SEG_C3       11
#define UI_ANIM_SEG_O0       12  /* the Options dialog's three pills (src/ui_conn.h) */
#define UI_ANIM_SEG_O1       13
#define UI_ANIM_SEG_O2       14
#define UI_ANIM_N            15  /* the pool's capacity: one past the last slot */

typedef struct {
    double  t0;      /* the ramp's own start stamp, copied from ng_expand.t0 */
    double  durMs;   /* the ramp's length - NG_POPUP_EXPAND_MS for every ng_expand */
    uint8_t inuse;   /* 0 = the slot is free */
} ui_anim_win;

/* The one pool this binary shares, the way the palette (th_pal) and the
   transitions flag (ng_anim_off) are in libs/engine: a file-scope `static`
   array here would give EVERY translation unit that includes this header its
   own copy, and the copies would not agree. The combobox is the surface that
   exposes it - its ramp registers from inside the libui archive
   (ui_combo_open -> ui_anim_reg, compiled only into ui.o), while the desktop
   loop's gate reads ui_anim_pool_live from the application translation unit
   (src/ui_input.h). With two copies the gate scans a slot the combobox never
   registered, reads the list quiet mid-reveal, and the dirty-flagged loop
   parks it - the reported dropped frames. Declared extern here, defined once
   in libs/ui/ui.c (libui is linked by every binary that can reach a combobox,
   and ui.o is pulled in whenever ui_combo_* or the pool itself is referenced);
   the self-contained tests that link no archive carry their own copy, the way
   test/stub_gpu.c carries ng_anim_off. */
extern ui_anim_win ui_anim_pool[UI_ANIM_N];

/* The window's progress on the ng_expand grid: the same division, the same
   ease-out-cubic, the same 1/256 quantization, the same transitions-off
   short-circuit as ng_expand_q, operation for operation. It is a mirror, not
   a call - the pool holds no ng_expand to hand over - and the mirror is the
   contract: the sweep in test/test_anim_pool.c fails if the two ever drift. */
NG_MAYBE_UNUSED static int ui_anim_win_q(double t0, double durMs, double nowMs) {
    if (ng_anim_off) return 256;
    double p = (nowMs - t0) / durMs;
    if (p <= 0.0) return 0;
    if (p >= 1.0) return 256;
    double inv = 1.0 - p;
    double ease = 1.0 - inv * inv * inv;
    int q = (int)(ease * 256.0 + 0.5);
    return q < 0 ? 0 : (q > 256 ? 256 : q);
}

/* Register the window of the ramp that just started: slot is the owner's id
   (the slot map above), t0 is the very stamp handed to ng_expand_start, and
   durMs is the ramp's length. Registering over a running slot replaces its
   window - the re-arm case - exactly as ng_expand_start replaces the ramp. A
   slot out of range or a non-positive length is refused: the pool never
   grows, and a zero-length ramp would divide by zero. */
NG_MAYBE_UNUSED static void ui_anim_reg(int slot, double t0, double durMs) {
    if (slot <= UI_ANIM_NONE || slot >= UI_ANIM_N || durMs <= 0.0) return;
    ui_anim_pool[slot].t0 = t0;
    ui_anim_pool[slot].durMs = durMs;
    ui_anim_pool[slot].inuse = 1;
}

/* Stop one window: the surface that owns it is going away mid-ramp (a menu
   closed, a list closed, a tree snapped shut, the dialog switched to another
   form) and the gate this pool replaces read it quiet through the ramp's
   .active bit or its kind guard. The windows of ramps that run to completion
   need no stop - they expire on the scan below. */
NG_MAYBE_UNUSED static void ui_anim_stop(int slot) {
    if (slot <= UI_ANIM_NONE || slot >= UI_ANIM_N) return;
    ui_anim_pool[slot].inuse = 0;
}

/* Stop a span of slots, inclusive. The modal's kind changes unwind the seven
   pill windows at once: the gate's Connect/Options kind guards go quiet with
   the form they name, and the windows have to follow or the loop would keep
   drawing for pills nobody can see. */
NG_MAYBE_UNUSED static void ui_anim_stop_range(int from, int to) {
    for (int s = from; s <= to; s++) ui_anim_stop(s);
}

/* The gate's question: is any registered ramp still travelling? A window
   whose whole ramp has elapsed is pruned on the scan - it reads 256 for the
   rest of time, the clock only moves forward - and a window that reads landed
   but has not elapsed yet is kept, because when transitions are switched back
   on a window that has not finished is a window the ng_expand_q gate would
   also read live again. */
NG_MAYBE_UNUSED static int ui_anim_pool_live(double nowMs) {
    int live = 0;
    for (int i = 1; i < UI_ANIM_N; i++) {
        ui_anim_win* w = &ui_anim_pool[i];
        if (!w->inuse) continue;
        if ((nowMs - w->t0) >= w->durMs) { w->inuse = 0; continue; }
        if (ui_anim_win_q(w->t0, w->durMs, nowMs) < 256) live = 1;
    }
    return live;
}

#endif /* UI_ANIM_POOL_H */
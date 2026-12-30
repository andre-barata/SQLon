/*
SQLon - ui.c
The one translation unit that builds libui.a. Gate rule: DOC.md - single-header
modules, one gate per binary. This file defines all nine UI_<MODULE>_IMPL gates,
so `ar` sees one object exporting the whole toolkit:

    ui_vm_*     (ui_viewmodel.h  - the layout tree)
    ui_field_*  (ui_field.h      - the one-line text model)
    ui_fieldui_* / ui_trim  (ui_fieldui.h - the shared text-box skin)
    ui_skin_*   (ui_skin.h      - the button/box/panel/row skin)
    ui_scroll_* (ui_scroll.h    - the wheel and keep-visible clamps)
    ui_bar_*    (ui_scrollbar.h - the scroll bar widget: geometry, paint, drag)
    ui_strip_*  (ui_strip.h     - the scrollable row: arrows, offset, presses)
    ui_combo_*  (ui_combobox.h  - the reusable dropdown combobox)
    ui_seg_*    (ui_seg.h       - the segment control: track, sliding pill)

The tests stay self-contained: they define whichever gate they need in their own
TU and do not link the archive.

Nothing in libs/ui includes anything in src/: the modules reach down into
libs/engine (config, common, gpu, text, res) and nothing else.
*/
#define UI_VIEWMODEL_IMPL
#define UI_FIELD_IMPL
#define UI_FIELDUI_IMPL
#define UI_SKIN_IMPL
#define UI_SCROLL_IMPL
#define UI_SCROLLBAR_IMPL
#define UI_STRIP_IMPL
#define UI_COMBOBOX_IMPL
#define UI_SEG_IMPL

#include "ui_viewmodel.h"
#include "ui_field.h"
#include "ui_fieldui.h"
#include "ui_skin.h"
#include "ui_scroll.h"
#include "ui_scrollbar.h"
#include "ui_strip.h"
#include "ui_combobox.h"
#include "ui_seg.h"

/* The animation pool's one definition (libs/ui/ui_anim_pool.h): every binary
   that links libui.a shares this copy - the combobox's ramp registers into it
   from ui.o, the desktop loop's gate (src/ui_input.h ui_anim_live) reads it
   from the application translation unit, and the two must be one array. The
   self-contained tests link no archive and carry their own copy. */
ui_anim_win ui_anim_pool[UI_ANIM_N];
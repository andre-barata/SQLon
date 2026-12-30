# libs/ui — the UI toolkit

The third static library (`build/linux-x64/libui.a`, the triple directory),
beside `libs/engine` and `libs/data`.
It holds the widgets the app's UI is built from — the layout tree, the one-line
text field, the combobox and the segment control, the skins they wear, the
scroll bar and the scrollable strip rows every pane shares, and the two scroll
clamps. It reaches down into `libs/engine`
(config, common, gpu, text) and into nothing else: no header here includes
anything in `src/`.

## Modules

| Header | Gate | What it is |
| --- | --- | --- |
| `ui_viewmodel.h` | `UI_VIEWMODEL_IMPL` | the layout tree: nodes, place, hit, paint, the fixed-point hover/down fades |
| `ui_field.h` | `UI_FIELD_IMPL` | the one-line text field model: value, caret, selection, editing commands |
| `ui_fieldui.h` | `UI_FIELDUI_IMPL` | the field's skin — paint, hit, drag, clipboard, keys — parameterised on the font and a clipboard hook; `ui_trim` lives here too |
| `ui_combobox.h` | `UI_COMBOBOX_IMPL` | `ui_combo_*`: the reusable combobox — a box with a dropdown arrow that opens a single-select list of text rows below it, filters, and reports the pick through a callback |
| `ui_seg.h` | `UI_SEG_IMPL` | `ui_seg_slide_*` / `ui_seg_rect` / `ui_seg_hit` / `ui_seg_draw`: the segment control — one control, not a row of buttons, its pill sliding between segments on the program's ease-out ramp |
| `ui_keycodes.h` | — | the `UI_KEY_*` codes and the letter/char macros; header-only, no gate |
| `ui_anim_pool.h` | — | `ui_anim_pool[]` / `ui_anim_reg` / `ui_anim_win_q`: every `ng_expand` ramp in the program, as fixed-capacity time windows the animation gate scans; header-only, no gate |
| `ui_winzone.h` | — | `ui_win_zone_at` and the `UI_WINZONE_*` bands: the grab strips a borderless window gives the pointer, so it resizes from edges and corners; header-only, no gate |
| `ui_skin.h` | `UI_SKIN_IMPL` | `ui_skin_button` / `ui_skin_box` / `ui_skin_panel` / `ui_skin_row`: the button cell, flat box, menu panel and row highlight, in the theme's own colours |
| `ui_scroll.h` | `UI_SCROLL_IMPL` | `ui_scroll_wheel` and `ui_scroll_keep`: the wheel step and the keep-visible nudge |
| `ui_scrollbar.h` | `UI_SCROLLBAR_IMPL` | `ui_bar_calc` / `ui_bar_draw` / `ui_bar_grab` / `ui_bar_scroll`: the scroll bar widget — track-and-thumb geometry, paint, press hit test, drag-to-offset |
| `ui_strip.h` | `UI_STRIP_IMPL` | `ui_strip_*`: the scrollable row — end arrows, scroll offset, arrow presses and their paint — for the tab rows that outgrow the window |
| `ui.c` | defines all gates | the one translation unit `ar` sees; the app links the archive |

## The gate rule

Every gated module is a single header with an implementation gate, the pattern
`libs/engine` and `libs/data` use: declarations and types are always visible,
definitions compile only in a translation unit that defines `UI_<G>_IMPL`
first. The gate closes with a matching pair —

```c
#endif /* UI_<G>_IMPL_DONE */
#endif /* UI_<G>_IMPL */
```

— because the `_IMPL_DONE` guard is what stops a second include of the same
header from compiling the definitions twice.

Exactly one gate may be defined per binary that links `libui.a`. `libs/ui/ui.c`
defines them all for the app; defining one in an application translation unit
as well compiles a second copy of the same symbols. The tests are the exception
and stay self-contained: the widget tests define whichever gate they need in
their own TU, link `stub_gpu.o`, and never link the archive.

## Invariants worth knowing

- **The field's view invariants** (`view` / `viewStart` / `viewKnown`) belong to
  the field, not to any one consumer. `ui_fieldui_view()` is the only place
  they are computed; the paint, hit, drag and key paths assume them current, and
  the headless harness reads them directly. Never recompute them per consumer.
- **`ui_fieldui_caret_x()` returns the absolute pixel** of the caret, the way
  `ng_text_advance` measures it from the start of the value. Callers that need
  it relative to the visible window subtract `f->view` themselves (the paint and
  the view clamp both do).
- **The blink clock stays in the app.** `ui_fieldui_paint()` takes a resolved
  `caretOn` bool; which field is focused, the modal grouping rule and the hold
  timer are app behaviour (`ui_focused_field`, `ui_field_same_group`,
  `ui_caret_tick` / `ui_caret_on` in `src/ui_modal.h`).
- **The skin decides nothing.** Which button is focused, which row is hovered,
  is the app's answer and arrives as an argument; the theme owns the colours.
- **The scroll clamps own their arithmetic.** Three rows per wheel turn and the
  least-move keep-visible rule live here once; the grid's horizontal
  keep-visible is deliberately not folded in — it walks column widths, one
  site's business. The strip rows' offset manager is its own module
  (`ui_strip.h`), beside rather than inside `ui_scroll.h`: it owns arrow
  regions and per-row step widths no pane shares.

## Build

The Makefile builds `libs/ui/ui.c` into `build/linux-x64/ui.o` and archives it as
`build/linux-x64/libui.a` (and `build/linux-x64/asan_ui.o` / the asan archive for
`make asan`).
`INC` carries `-Ilibs/ui`, so `#include "ui_fieldui.h"` resolves from the app.
Windows builds add the same object to both `.exe` link lines.
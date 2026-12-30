/*
SQLon - ui_skin.h
The drawings the app repeats: a button cell, a flat box, a menu panel and a
row highlight, plus the frost popup surface (ui_skin_popup) every menu, list
and dialog wears. They lived as near-identical copies (the Connect form's three
blocks, the find bar's buttons and close cross, the context menu and completion
list's panel and selected row, the tree's row highlight); the copies are gone and
what each site drew is what this file draws, colour for colour, radius for radius.

Nothing here decides state - which button is focused, which row is hovered, is the
app's answer and arrives as an argument. The theme (ng_config.h) owns the colours;
a site wanting a different border keeps its own (why ui_skin_button takes the
default-button flag rather than a border). The `hot` of a button or box is an
instant ternary, not a fade: the one hover that ramps is the view model's wash
(ui_viewmodel.h's vm_wash), and these cells are drawn outside the tree, where no
ramp drives them.

Gate rule: DOC.md. Gate UI_SKIN_IMPL; libs/ui/ui.c defines it for the app.
*/
#ifndef UI_SKIN_H
#define UI_SKIN_H

#include "ng_config.h"
#include "ng_gpu.h"
#include "ng_text.h"

/* ---- declarations ----
   A button cell: rounded box, centred label. active = focused or on (the cell the
   keyboard or the form has chosen), hot = the pointer is on it, def = the dialog's
   default button, whose idle border is the accent's dim rather than the plain
   border. lh is the label's line height, for vertical centring.
   Radius 4, border 1 px (2 px when active) - every cell in the app wears it. */
void ui_skin_button(ng_gpu* g, ng_text* t, int face, int em,
                      int x, int y, int w, int h, const char* label,
                      int active, int hot, int def, int lh);

/* A flat box: the find bar's buttons and its close cross. Gradient panel when
   hot, plain background otherwise, 1 px border, radius as given (3 there, 4 on
   the menus - the disagreement is the sites', and it is kept). */
void ui_skin_box(ng_gpu* g, int x, int y, int w, int h, int hot, int radius);

/* A menu panel: the context menu and the completion list. A frost popup
   surface - ui_skin_popup at radius 4. */
void ui_skin_panel(ng_gpu* g, int x, int y, int w, int h);

/* A row highlight: the 2 px inset band the tree, the context menu and the
   completion list draw under the selected or hovered row. */
void ui_skin_row(ng_gpu* g, int x, int y, int w, int rowH);

/* ------------------------------------------------------- popup surfaces ----
   The frost every popup wears: a twelve-step symmetric shadow under a dark,
   slightly translucent rounded panel with a 1 px border. There is no blur
   primitive and none is wanted - the GL and DX11 backends must draw the same
   bytes - so the soft edge is the overlap of twelve dark rounded rects. The
   shape is twelve steps at 1 px per step (a 12 px band), alphas 9 down to 3,
   calibrated so the pixel next to the border sits ~8 below the background on
   dark themes and the ramp fades to nothing at the band edge; each step i
   (12 farthest, lightest, drawn first) is the panel rect grown by i px on
   every side with radius + i.

   Inline, not gated like the four above: the view model's dropdowns and the
   combobox's list draw through them from gates that link no libui, and a
   gated definition would leave those tests with a symbol nothing defines. */
static inline void ui_skin_shadow(ng_gpu* g, int x, int y, int w, int h, int radius) {
    static const ng_color ng_popup_shadow_steps[13] = {
        { 0, 0, 0, 0 },
        th_popup_shadow,  th_popup_shadow_2,  th_popup_shadow_3,  th_popup_shadow_4,
        th_popup_shadow_5, th_popup_shadow_6, th_popup_shadow_7,  th_popup_shadow_8,
        th_popup_shadow_9, th_popup_shadow_10, th_popup_shadow_11, th_popup_shadow_12
    };
    for (int i = NG_POPUP_SHADOW_STEPS; i >= 1; i--) {
        ng_gpu_round(g, (float)(x - i), (float)(y - i),
                     (float)(w + 2 * i), (float)(h + 2 * i), (float)(radius + i),
                     ng_popup_shadow_steps[i], ng_popup_shadow_steps[i],
                     ng_popup_shadow_steps[i], 0);
    }
}

/* The expand ramp's clip, the one all four growing surfaces share (the menu
   bar's dropdowns, the combobox's list, the context menu and its submenus):
   push the clip stack and intersect it with the node's rect grown by
   NG_POPUP_SHADOW_BAND px on every side, the bottom edge still walking down
   with progress q (0..256, ng_expand_q). The band is a superset of the
   twelve-px halo, so the ramp's clip never cuts the shadow on any side, and
   the caller pops when the surface is done - a landed ramp is not clipped at
   all. Inline, not gated, for the same reason as ui_skin_shadow above: the
   view model and the combobox draw through it from gates that link no libui. */
static inline void ui_skin_expand_clip(ng_gpu* g, int x, int y, int w, int h, int q) {
    ng_gpu_clip_push(g);
    ng_gpu_clip_intersect(g, x - NG_POPUP_SHADOW_BAND,
                          y - NG_POPUP_SHADOW_BAND,
                          w + 2 * NG_POPUP_SHADOW_BAND,
                          (h * q + 128) / 256 + 2 * NG_POPUP_SHADOW_BAND);
}

/* The popup surface itself: shadow, then the frost panel - fill and solid
   contour in one draw, so whatever the surface carries (rows, labels, buttons)
   is drawn over it and stays crisp. radius is the panel's corner radius - 4
   on the menus and lists, 6 on the dialogs.

   The panel is frosted glass. Before anything of this surface is
   drawn, the scene as it stands - every pixel behind the popup, no popup
   surface of this frame yet - is snapshotted to a screen-sized texture
   (ng_gpu_frost_scene), and the frost fill below samples that texture
   blurred and lifts it toward a milky scatter white, so the window behind a
   popup reads through it as diffuse frost rather than as a flat translucent
   sheet. The border ring is drawn at its full alpha - a solid contour around
   the glass. The snapshot excludes this surface's own shadow and
   fill (they land on the target after it) and includes any popup drawn
   earlier in the frame, which is what actually sits behind this one; and it
   is cached against the scene hash (ng_gpu_frost_scene), so a frame whose
   draws behind the popup did not change reuses the previous snapshot. */
/* ui_skin_popup split at the frost line. The sites that raise a popup under
   its ramp clip take the snapshot BEFORE the clip goes up - the copy is of the
   whole target (a clip would cut the blit), and the scene hash must not carry
   the ramp's own clip, or every frame of the ramp looks like a new scene and
   pays for a re-snapshot - then draw the shadow and fill with the clip up.
   The pixels are the ones ui_skin_popup would have drawn under the clip. */
static inline void ui_skin_popup_body(ng_gpu* g, int x, int y, int w, int h, int radius) {
    ui_skin_shadow(g, x, y, w, h, radius);
    ng_gpu_round_frost(g, (float)x, (float)y, (float)w, (float)h, (float)radius,
                       th_popup, th_popup, th_border, 1);
}

static inline void ui_skin_popup(ng_gpu* g, int x, int y, int w, int h, int radius) {
    ng_gpu_frost_scene(g, (float)x, (float)y, (float)w, (float)h);
    ui_skin_popup_body(g, x, y, w, h, radius);
}

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_SKIN_IMPL
#ifndef UI_SKIN_IMPL_DONE
#define UI_SKIN_IMPL_DONE

void ui_skin_button(ng_gpu* g, ng_text* t, int face, int em,
                      int x, int y, int w, int h, const char* label,
                      int active, int hot, int def, int lh) {
    ng_color bg = active ? th_accent_down : (hot ? th_panel_hi : th_panel);
    ng_color bd = active ? th_accent : (def ? th_accent_dim : th_border);
    ng_gpu_round(g, x, y, w, h, 4, bg, bg, bd, active ? 2 : 1);
    int lw = ng_text_advance(t, face, em, label, 0);
    ng_text_draw(g, t, face, em, x + (w - lw) / 2, y + (h - lh) / 2,
                   label, th_text_bright, w);
}

void ui_skin_box(ng_gpu* g, int x, int y, int w, int h, int hot, int radius) {
    ng_gpu_round(g, x, y, w, h, radius,
                   hot ? th_panel_top : th_bg, hot ? th_panel_bot : th_bg,
                   hot ? th_accent : th_border, 1);
}

void ui_skin_panel(ng_gpu* g, int x, int y, int w, int h) {
    ui_skin_popup(g, x, y, w, h, 4);
}

void ui_skin_row(ng_gpu* g, int x, int y, int w, int rowH) {
    ng_gpu_rect(g, x + 2, y, w - 4, rowH, th_sel);
}

#endif /* UI_SKIN_IMPL_DONE */
#endif /* UI_SKIN_IMPL */

#endif /* UI_SKIN_H */
/*
SQLon - ui_seg.h
The segment control: a horizontal selector that is ONE control, not a row of
buttons. A dark rounded track; one of its segments wears the pressed-accent
pill - the fill the dialog's OK button wears - an antialiased filled shape and
nothing else: no stroke of its own, no halo around it. When the choice changes
the pill slides from the segment it leaves to the segment it arrives at on the
same quantized ease-out ramp every other reveal in the program rides. The look
is the reference's - dark track, accent pill, bright label on the active
segment, dim label elsewhere, brighter still under the pointer - in the theme's
own tokens, at the app's own sizes. The border family stays reserved for the
keyboard and selection rings: the pill carries no border, and the focus ring
elsewhere is untouched.

The radius rule: one third of the control's height on the track AND on the
pill. The edges are a third round, a third flat, a third round - not a stadium -
and h/3 on both keeps the pill's curve inside the track's at the ends.

Nothing here decides state beyond the slide: which segment is on is the app's
answer and arrives as `s->to`, and the ramp it slides on is the shared ng_expand
(one clock, one curve, one 1/256 grid, so a resting frame is bit-identical
whatever the optimisation level). The render path allocates nothing.

Gate rule: DOC.md. Gate UI_SEG_IMPL; libs/ui/ui.c defines it for the app.
*/
#ifndef UI_SEG_H
#define UI_SEG_H

#include "ng_config.h"
#include "ng_gpu.h"
#include "ng_text.h"

/* The radius rule, written once: a third of the height, on track and pill. */
#define NG_SEG_RADIUS(h) ((h) / 3.0f)

/* ---- declarations ----
   The slide state: which segment the pill shows as on, the one it left, and the
   ramp between. Fixed size, no allocator, held by whoever owns the control -
   the Connect form keeps one per segmented control in its modal struct. */
typedef struct {
    int from;                    /* segment the pill is sliding away from */
    int to;                      /* segment the pill shows as on          */
    ng_expand slide;             /* the shared ease-out-cubic ramp, 0..256 */
} ui_seg_slide;

/* A control that has just come into being shows its segment without a slide:
   a pill that slid in from nowhere on the first frame is a pill nobody chose. */
void ui_seg_slide_init(ui_seg_slide* s, int active);
/* The choice changed. When the index differs from the one on screen the ramp
   starts and the pill walks from the old segment to the new; when it does not,
   nothing moves (and a ramp still running toward the same segment is left to
   land). The answer is whether a ramp started: 1 when the pill is now walking,
   0 when the click changed nothing - the app registers the ramp's window in
   the pool (libs/ui/ui_anim_pool.h) on the 1s, and a click on the segment
   already on screen registers nothing. */
int ui_seg_slide_set(ui_seg_slide* s, int active, double nowMs);

/* The geometry, so paint, hit test and the app's layout agree on where the
   segments are: n equal segments across w, the last one taking the remainder
   so the pair spans the track exactly. */
void ui_seg_rect(int x, int w, int n, int i, int* rx, int* rw);
/* Which segment the pointer is over, or -1: the hit test the click and the
   hover both read, so a highlight on one segment and an answer on the next is
   a pointer that lies - the one rule every hit test here sticks to. */
int ui_seg_hit(int x, int y, int w, int h, int n, int mx, int my);

/* The whole control in one draw: track, sliding pill, labels.
   x/y/w/h are the track's rectangle in the space the caller paints in (the
   Connect form maps it through the dialog's grow-from-centre scale and passes
   the mapped numbers; the widget itself is scale-free). labels is n static
   strings; hover is the segment under the pointer or -1 (the caller hit-tests
   it, the widget only brightens); lh is the label's line height for vertical
   centring. Allocation-free: stack and the existing draw primitives. */
void ui_seg_draw(ng_gpu* g, ng_text* t, int face, int em,
                 int x, int y, int w, int h,
                 const char* const* labels, int n,
                 const ui_seg_slide* s, int hover, double nowMs, int lh);

/* ---------------------------------------------------------- implementation ---- */
#ifdef UI_SEG_IMPL
#ifndef UI_SEG_IMPL_DONE
#define UI_SEG_IMPL_DONE

void ui_seg_slide_init(ui_seg_slide* s, int active) {
    s->from = active;
    s->to = active;
    s->slide.active = 0;         /* landed: the read answers 256, no slide */
}

int ui_seg_slide_set(ui_seg_slide* s, int active, double nowMs) {
    if (active == s->to) return 0;
    s->from = s->to;
    s->to = active;
    ng_expand_start(&s->slide, nowMs);
    return 1;
}

void ui_seg_rect(int x, int w, int n, int i, int* rx, int* rw) {
    int sw = w / n;
    *rx = x + i * sw;
    *rw = (i == n - 1) ? w - (n - 1) * sw : sw;
}

int ui_seg_hit(int x, int y, int w, int h, int n, int mx, int my) {
    if (n <= 0 || w <= 0 || h <= 0) return -1;
    if (mx < x || mx >= x + w || my < y || my >= y + h) return -1;
    int i = (mx - x) * n / w;
    return i < 0 ? 0 : (i > n - 1 ? n - 1 : i);
}

void ui_seg_draw(ng_gpu* g, ng_text* t, int face, int em,
                 int x, int y, int w, int h,
                 const char* const* labels, int n,
                 const ui_seg_slide* s, int hover, double nowMs, int lh) {
    if (n <= 0 || w <= 0 || h <= 0) return;
    const float r = NG_SEG_RADIUS(h);

    /* The track: the dark groove. No border - the reference's track is a flat
       darker band, and on the frost panel a darker fill is already an edge. */
    ng_gpu_round(g, (float)x, (float)y, (float)w, (float)h, r,
                 th_bg_dim, th_bg_dim, (ng_color){0, 0, 0, 0}, 0);

    /* The pill: where it is on the ramp between the segment it left and the
       one it arrives at. The ramp is the shared one - quantized to the 1/256
       grid, ease-out cubic - so a settled control draws the pill exactly on
       the active segment and a frame mid-slide is the same bytes on every
       backend. */
    const float tt = (float)ng_expand_q(&s->slide, nowMs) / 256.0f;
    int fx, fw, tx_, tw;
    ui_seg_rect(x, w, n, s->from, &fx, &fw);
    ui_seg_rect(x, w, n, s->to, &tx_, &tw);
    const float px = (float)fx + ((float)tx_ - (float)fx) * tt;
    const float pw = (float)fw + ((float)tw - (float)fw) * tt;

    /* The pill itself, the control's whole edge treatment: the antialiased
       fill the dialog's OK button wears - the theme's pressed accent, the same
       entry in both schemes - and nothing else. No stroke, no halo: the fill's
       own antialiased edge is the edge, and the border family stays reserved
       for the keyboard and selection rings. */
    ng_gpu_round(g, px, (float)y, pw, (float)h, r,
                 th_accent_down, th_accent_down, (ng_color){0, 0, 0, 0}, 0);

    /* The labels: bright on the active segment and under the pointer, dim
       elsewhere - the path dialog's offers' rule, one vocabulary. Centred in
       the segment, on the line height the caller measured. */
    for (int i = 0; i < n; i++) {
        int rx, rw;
        ui_seg_rect(x, w, n, i, &rx, &rw);
        const int lw = ng_text_advance(t, face, em, labels[i], 0);
        const ng_color col = (i == s->to || i == hover) ? th_text_bright : th_text_dim;
        ng_text_draw(g, t, face, em,
                     rx + (rw - lw) / 2, y + (h - lh) / 2,
                     labels[i], col, rw);
    }
}

#endif /* UI_SEG_IMPL_DONE */
#endif /* UI_SEG_IMPL */

#endif /* UI_SEG_H */
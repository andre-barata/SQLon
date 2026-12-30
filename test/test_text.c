/* SQLon - tests for the text engine: atlas baking, metrics, tab stops,
   caret <-> pixel mapping. Baking runs without a GPU (gpu == NULL keeps the
   atlas on the CPU), so the whole font pipeline is unit-testable and ASan-safe. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "ng_common.h"
#include "ng_config.h"
#define NG_RES_IMPL
#include "ng_res.h"
#define NG_TEXT_IMPL
#include "ng_text.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ng_text T;

static void test_metrics(void) {
    CHECK(T.ready, "text engine ready");
    int uis[] = NG_UI_SIZES, mons[] = NG_MONO_SIZES;
    for (int i = 0; i < NG_UI_NSIZES; i++) {
        int lh = ng_text_line_height(&T, NG_FONT_UI, uis[i]);
        CHECK(lh > 0, "ui line height at em %d: %d", uis[i], lh);
        CHECK(lh >= uis[i] && lh < uis[i] * 3, "ui line height is sane at em %d: %d", uis[i], lh);
        if (i) CHECK(lh > ng_text_line_height(&T, NG_FONT_UI, uis[i - 1]), "line heights grow with the size");
    }
    for (int i = 0; i < NG_MONO_NSIZES; i++) {
        int lh = ng_text_line_height(&T, NG_FONT_MONO, mons[i]);
        CHECK(lh >= mons[i], "mono line height at em %d: %d", mons[i], lh);
    }
    int a = ng_text_ascent(&T, NG_FONT_UI, 13), h = ng_text_line_height(&T, NG_FONT_UI, 13);
    CHECK(a > 0 && a < h, "ascent %d inside line height %d", a, h);
}

/* The sizes the program asks for by name, and the steps Ctrl++ walks.

   find_size() answers a request for a size the atlas does not hold by drawing the
   nearest one it does - right for a label, a silent lie for a control that puts a
   number on screen (ask for 15 px, see 14 px while every constant says 15). Two
   things follow, both checked here: every size spelled in ng_config.h, or derived
   from one, is a size the face it is used with really holds; and the steps the
   font shortcuts take land on that list at every point, stopping at its ends
   rather than wrapping or inventing. */
static void test_sizes(void) {
    int uiAsked[] = { NG_UI_FONT_SIZE, NG_GUTTER_FONT_SIZE,
                      NG_GRID_FONT_SIZE, NG_GRID_FONT_SIZE - 2 };
    for (unsigned i = 0; i < sizeof uiAsked / sizeof uiAsked[0]; i++)
        CHECK(ng_text_has_size(&T, NG_FONT_UI, uiAsked[i]),
              "the UI face is asked for %d px and does not hold it", uiAsked[i]);
    int monoAsked[] = { NG_EDITOR_FONT_SIZE, NG_GRID_FONT_SIZE };
    for (unsigned i = 0; i < sizeof monoAsked / sizeof monoAsked[0]; i++)
        CHECK(ng_text_has_size(&T, NG_FONT_MONO, monoAsked[i]),
              "the mono face is asked for %d px and does not hold it", monoAsked[i]);

    for (int from = 6; from <= 40; from++) {
        int up = ng_text_step_size(&T, NG_FONT_MONO, from, +1);
        int dn = ng_text_step_size(&T, NG_FONT_MONO, from, -1);
        CHECK(up >= from, "stepping up from %d went to %d", from, up);
        CHECK(dn <= from, "stepping down from %d went to %d", from, dn);
        if (up != from)
            CHECK(ng_text_has_size(&T, NG_FONT_MONO, up),
                  "a step up from %d lands on %d px, which is not drawn", from, up);
        if (dn != from)
            CHECK(ng_text_has_size(&T, NG_FONT_MONO, dn),
                  "a step down from %d lands on %d px, which is not drawn", from, dn);
    }
    /* the ends of the list are where stepping stops */
    int mons[] = NG_MONO_SIZES, hi = 0, lo = 1 << 30;
    for (int i = 0; i < NG_MONO_NSIZES; i++) {
        if (mons[i] > hi) hi = mons[i];
        if (mons[i] < lo) lo = mons[i];
    }
    CHECK(ng_text_has_size(&T, NG_FONT_MONO, lo), "the mono face holds its smallest size %d", lo);
    CHECK(ng_text_has_size(&T, NG_FONT_MONO, hi), "the mono face holds its largest size %d", hi);
    CHECK(ng_text_step_size(&T, NG_FONT_MONO, hi, +1) == hi, "the largest size does not step past itself");
    CHECK(ng_text_step_size(&T, NG_FONT_MONO, lo, -1) == lo, "the smallest size does not step below itself");
}

static void test_widths(void) {
    const char* q = "SELECT * FROM dbo.Person p JOIN Address a ON a.ID = p.ID;";
    int w12 = ng_text_width(&T, NG_FONT_MONO, 12, q, 0);
    int w16 = ng_text_width(&T, NG_FONT_MONO, 16, q, 0);
    int w24 = ng_text_width(&T, NG_FONT_MONO, 24, q, 0);
    CHECK(w12 > 0 && w16 > w12 && w24 > w16, "widths grow with the size: %d %d %d", w12, w16, w24);
    /* a monospace face scales almost exactly with em */
    double r16 = (double)w16 / w12, r24 = (double)w24 / w12;
    CHECK(fabs(r16 - 16.0 / 12.0) < 0.05, "mono scales with em: %.3f vs %.3f", r16, 16.0 / 12.0);
    CHECK(fabs(r24 - 24.0 / 12.0) < 0.05, "mono scales with em: %.3f vs %.3f", r24, 24.0 / 12.0);

    /* monospace: the pen advance of every codepoint is identical, which is what
       makes column alignment and caret math exact (the ink box differs) */
    float penA = 0, penB = 0, penC = 0;
    for (const char* p = "MMMMMMMMMM"; *p; ) { int u; penA = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, penA, &u); p += u; }
    for (const char* p = "iiiiiiiiii"; *p; ) { int u; penB = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, penB, &u); p += u; }
    for (const char* p = "0000000000"; *p; ) { int u; penC = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, penC, &u); p += u; }
    CHECK(penA == penB && penB == penC, "mono pen advances are equal: %f %f %f", penA, penB, penC);
    /* width() is the ink box: it never exceeds the pen advance */
    int inkW = ng_text_width(&T, NG_FONT_MONO, 16, "WWWWWWWWWW", 0);
    CHECK(inkW <= (int)(penC + 1) && inkW > (int)(penC * 0.5f), "ink width (%d) tracks the advance (%f)", inkW, penC);

    /* advance vs ink: layout needs the pen travel, which is what a clipped cell
       box has to fit (ink alone under-measures dates and long identifiers) */
    const char* dt = "2007-04-01 00:00:00.000";
    int adv = ng_text_advance(&T, NG_FONT_MONO, 13, dt, 0);
    int ink = ng_text_width(&T, NG_FONT_MONO, 13, dt, 0);
    CHECK(adv >= ink && adv > 100, "date advance %d covers the ink %d", adv, ink);
    CHECK(ng_text_advance(&T, NG_FONT_MONO, 13, "M", 0) > 0, "single glyph advance");
    CHECK(ng_text_advance(&T, NG_FONT_MONO, 13, "", 0) == 0, "empty string has no advance");
    CHECK(ng_text_advance(&T, NG_FONT_MONO, 13, "\t", 0) > 0, "tab advances the pen");
    int capped = ng_text_advance(&T, NG_FONT_MONO, 13, dt, 40);
    CHECK(capped >= 40 && capped <= 40 + 2 * ng_text_advance(&T, NG_FONT_MONO, 13, "M", 0),
          "advance stops after the glyph that crosses maxW: %d", capped);

    /* UI face is proportional: different strings, different widths */
    CHECK(ng_text_width(&T, NG_FONT_UI, 13, "iiiiiiiiii", 0) < ng_text_width(&T, NG_FONT_UI, 13, "MMMMMMMMMM", 0),
          "ui face is proportional");

    /* maxW stops measuring early (used for culling off-screen columns) */
    int all = ng_text_width(&T, NG_FONT_UI, 13, q, 0);
    int part = ng_text_width(&T, NG_FONT_UI, 13, q, 40);
    CHECK(part > 0 && part <= all, "maxW limits the measurement: %d of %d", part, all);

    /* UTF-8: two bytes, one glyph */
    CHECK(ng_text_width(&T, NG_FONT_UI, 13, "\xc3\xa9", 0) == ng_text_width(&T, NG_FONT_UI, 13, "\xc3\xa9", 0), "utf8 stable");
    {
        int one = ng_text_width(&T, NG_FONT_UI, 13, "\xc3\xa9", 0);
        int two = ng_text_width(&T, NG_FONT_UI, 13, "\xc3\xa9\xc3\xa9", 0);
        CHECK(two > one && two < 2 * one + 3, "two accents measure wider but not double: %d vs %d", two, one);
    }
    /* unknown codepoints draw nothing but must not crash or advance wildly */
    int wUnknown = ng_text_width(&T, NG_FONT_UI, 13, "\xef\xbf\xbf", 0);
    CHECK(wUnknown >= 0 && wUnknown < 40, "unknown codepoint is quiet: %d", wUnknown);
    /* measurement stops at a newline: one line only */
    CHECK(ng_text_width(&T, NG_FONT_UI, 13, "ab\ncd", 0) == ng_text_width(&T, NG_FONT_UI, 13, "ab", 0), "measures one line");
    CHECK(ng_text_width(&T, NG_FONT_UI, 13, "", 0) == 0, "empty string");
}

static void test_tabs(void) {
    int one = ng_text_width(&T, NG_FONT_MONO, 16, " ", 0);
    int tab = ng_text_width(&T, NG_FONT_MONO, 16, "\t", 0);
    CHECK(tab >= one * 3, "tab stop is several spaces wide: %d vs %d", tab, one);
    float spacePen = 0;
    for (const char* p = "    "; *p; ) { int u; spacePen = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, spacePen, &u); p += u; }
    CHECK(tab == (int)(spacePen + 0.5f), "mono tab = 4 space advances: tab %d, spaces %f", tab, spacePen);
    /* a tab snaps to the next stop, not to a fixed width */
    int t1 = ng_text_width(&T, NG_FONT_MONO, 16, "\t", 0);
    int t2 = ng_text_width(&T, NG_FONT_MONO, 16, "  \t", 0);
    CHECK(t2 == t1, "tab after 2 chars lands on the same stop: %d vs %d", t2, t1);
    int t3 = ng_text_width(&T, NG_FONT_MONO, 16, "    \t", 0);
    CHECK(t3 == 2 * t1, "tab after a full stop advances a whole stop: %d vs %d", t3, 2 * t1);

    /* pen advance agrees with the measured width, including tabs */
    const char* s = "ab\tcd";
    float pen = 0;
    for (const char* p = s; *p; ) {
        int used = 0;
        pen = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, pen, &used);
        CHECK(used > 0, "pen advance consumed bytes");
        p += used;
    }
    {
        int ink = ng_text_width(&T, NG_FONT_MONO, 16, s, 0);
        CHECK(fabs((double)pen - (double)ink) <= 2, "advance and ink width agree: %f vs %d", pen, ink);
    }
}

static void test_hit_x(void) {
    /* walking the string and asking "which byte is at this x" must round-trip */
    const char* lines[] = {
        "SELECT * FROM dbo.Person;",
        "WHERE a = 'text' AND b = 123",
        "\xc3\xa9l\xc3\xa8ve -- unicode comment",
        "col\t1\tcol2",
    };
    for (unsigned li = 0; li < sizeof(lines) / sizeof(lines[0]); li++) {
        const char* s = lines[li];
        float pen = 0;
        int prevByte = 0;
        for (const char* p = s; *p; ) {
            int used = 0;
            float before = pen;
            pen = ng_text_pen_advance(&T, NG_FONT_MONO, 16, p, pen, &used);
            /* a click in the middle of the character maps back to it */
            float mid = (before + pen) * 0.5f;
            int hit = ng_text_hit_x(&T, NG_FONT_MONO, 16, s, mid);
            CHECK(hit >= prevByte && hit <= prevByte + used, "hit at %.1f landed in [%d,%d]: %d (%s)",
                  mid, prevByte, prevByte + used, hit, s);
            prevByte += used;
            p += used;
        }
        CHECK(ng_text_hit_x(&T, NG_FONT_MONO, 16, s, 100000.0f) == (int)strlen(s), "far right hits the end");
        CHECK(ng_text_hit_x(&T, NG_FONT_MONO, 16, s, -100.0f) == 0, "far left hits the start");
    }
}

/* What the atlas holds when the display says a pixel is half as big as the one the
   layout counts. The sizes asked for stay in logical pixels - the row heights a
   person sees are the same either way - while the glyphs behind them double, which
   is what keeps text drawn at 2x rather than stretched to it. */
static void test_scale(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    ng_text U;
    CHECK(!ng_text_init(&U, NULL, 2.0f, ui->data, mono->data), "the atlas bakes for a 2x display");

    for (int fi = 0; fi < NG_FONT_MAX; fi++) {
        if (!U.faces[fi].ttf && fi == NG_FONT_MONO) {}
        ng_face* a = &T.faces[fi];
        ng_face* b = &U.faces[fi];
        CHECK(b->nsizes == a->nsizes, "%s offers %d sizes at 2x, %d at 1x", b->name, b->nsizes, a->nsizes);
        for (int i = 0; i < a->nsizes && i < b->nsizes; i++) {
            CHECK(b->base[i] == a->base[i], "%s %d px is asked for as %d px at 2x", a->name, a->base[i], b->base[i]);
            CHECK(b->sizes[i] == 2 * a->base[i], "%s %d px is baked at %d px for a 2x display",
                  a->name, b->base[i], b->sizes[i]);
        }
    }

    int uis[] = NG_UI_SIZES, mons[] = NG_MONO_SIZES;
    for (unsigned i = 0; i < sizeof uis / sizeof uis[0]; i++) {
        int one = ng_text_line_height(&T, NG_FONT_UI, uis[i]);
        int two = ng_text_line_height(&U, NG_FONT_UI, uis[i]);
        CHECK(abs(one - two) <= 1, "%d px of %s is a %d px row at 1x and %d px at 2x",
              uis[i], T.faces[NG_FONT_UI].name, one, two);
    }
    for (unsigned i = 0; i < sizeof mons / sizeof mons[0]; i++) {
        const char* s = "SELECT a.b FROM c AS d;";
        int one = ng_text_advance(&T, NG_FONT_MONO, mons[i], s, 0);
        int two = ng_text_advance(&U, NG_FONT_MONO, mons[i], s, 0);
        CHECK(abs(one - two) <= 2, "%s at %d px is %d logical px wide at 1x and %d at 2x",
              s, mons[i], one, two);
    }

    /* A pointer lands in logical pixels, so the codepoint it picks must be the same
       one whichever display the window is on. */
    const char* s = "SELECT FirstName FROM Person";
    int pen = 0;
    for (const char* q = s; *q; q++) {
        int mid = pen + ng_text_advance(&T, NG_FONT_MONO, 16, " ", 0) / 2;
        CHECK(ng_text_hit_x(&U, NG_FONT_MONO, 16, s, mid) ==
              ng_text_hit_x(&T, NG_FONT_MONO, 16, s, mid),
              "%s clicked %d px in picks a different letter at 2x", s, mid);
        pen += ng_text_advance(&T, NG_FONT_MONO, 16, q, 1);
    }
    ng_text_free(&U);
}

/* The coverage curve is a runtime value, and the atlas is the only thing that
   reads it. Dark bakes NG_GAMMA (pow(i, 1/NG_GAMMA), concave lift 
   the dark digest is pinned to it by test/atlas.sha); light bakes the
   blend, NG_GAMMA_LIGHT: the dark exponent mixed NG_GAMMA_LIGHT_MIX of the way
   toward the mirror's (the full mirror read too thin - the operator's call). A
   theme switch re-bakes every face on the new curve; the same curve asked for
   twice costs nothing. What the re-bake must NOT move is the layout: the same
   bytes at the same sizes bake to the same metrics, so the rows a person sees
   are the same in either scheme. */
static void test_gamma(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    unsigned char darkTab[256], lightTab[256];
    for (int i = 0; i < 256; i++) {
        darkTab[i]  = (unsigned char)(pow((double)i, 1.0 / NG_GAMMA) *
                                      (256.0 / pow(256.0, 1.0 / NG_GAMMA)));
        lightTab[i] = (unsigned char)(pow((double)i, 1.0 / NG_GAMMA_LIGHT) *
                                      (256.0 / pow(256.0, 1.0 / NG_GAMMA_LIGHT)));
    }

    /* the live atlas was baked on the dark curve - the digest's promise */
    CHECK(T.gammaV == NG_GAMMA, "the atlas bakes at the dark gamma %g, holds %g", NG_GAMMA, T.gammaV);
    for (int i = 0; i < 256; i++)
        CHECK(T.gamma[i] == darkTab[i], "gamma table entry %d is %d, the dark formula says %d",
              i, T.gamma[i], darkTab[i]);

    /* the blend anchors at 0, and everywhere between it sits under the dark
       one - the dark table lifts the midtones, the blend trims them, less
       than the full mirror did. The top still parts ways the way the mirror's
       did: the scale factor is 256/pow(256, e), so i = 255 lands at
       256*(255/256)^e - 255.4 under the dark curve's e = 1/1.8 (255 on the
       table), 254.8 under the blend's e = 1.178 and 254.2 under the full
       mirror's e = 1.8 (both 254 on the table): the blend keeps the halo's
       bite and stays one level under at full coverage. The exponent spends
       one level there; that is the falloff, documented here rather than
       fixed, and the light-theme crops are where it gets eyeballed. */
    CHECK(lightTab[0] == 0, "the light curve anchors at 0");
    CHECK(lightTab[255] == 254, "the 50% blend lands full coverage at 254, one level under");
    for (int i = 1; i < 255; i++) {
        CHECK(lightTab[i] <= darkTab[i], "the light curve sits under the dark one at %d (%d vs %d)",
              i, lightTab[i], darkTab[i]);
        CHECK(lightTab[i] >= lightTab[i - 1], "the light curve is monotone at %d", i);
    }
    CHECK(lightTab[128] < darkTab[128], "the blend bites at the midtones: %d vs %d",
          lightTab[128], darkTab[128]);

    /* the re-bake: the table becomes the blend, the layout does not move */
    int lh0 = ng_text_line_height(&T, NG_FONT_UI, 13);
    int adv0 = ng_text_advance(&T, NG_FONT_MONO, 16, "SELECT a.b FROM c AS d;", 0);
    CHECK(!ng_text_set_gamma(&T, NG_GAMMA_LIGHT, ui->data, mono->data), "the light re-bake succeeds");
    CHECK(T.gammaV == NG_GAMMA_LIGHT, "the atlas now holds %g", T.gammaV);
    for (int i = 0; i < 256; i++)
        CHECK(T.gamma[i] == lightTab[i], "after the re-bake entry %d is %d, the blend says %d",
              i, T.gamma[i], lightTab[i]);
    CHECK(ng_text_line_height(&T, NG_FONT_UI, 13) == lh0, "the re-bake does not move the line height");
    CHECK(ng_text_advance(&T, NG_FONT_MONO, 16, "SELECT a.b FROM c AS d;", 0) == adv0,
          "the re-bake does not move the advance");

    /* the same curve again is a no-op: the table stays the blend (the re-bake
       path is skipped before anything is rebuilt) */
    CHECK(!ng_text_set_gamma(&T, NG_GAMMA_LIGHT, ui->data, mono->data), "the same curve is accepted");
    CHECK(T.gammaV == NG_GAMMA_LIGHT, "the no-op keeps the curve");
    for (int i = 0; i < 256; i++)
        CHECK(T.gamma[i] == lightTab[i], "the no-op keeps entry %d", i);

    /* and back: the dark table is deterministic, entry for entry - the round
       trip the Options dialog takes must land on the pixels it started from */
    CHECK(!ng_text_set_gamma(&T, NG_GAMMA, ui->data, mono->data), "the dark re-bake succeeds");
    for (int i = 0; i < 256; i++)
        CHECK(T.gamma[i] == darkTab[i], "back on dark, entry %d is %d again", i, T.gamma[i]);

    /* the re-bake happens at the CURRENT device scale: a 2x atlas re-baked on
       the light curve still bakes its sizes at 2x - the curve changes what is
       copied into the atlas, never the pixels it is copied into */
    ng_text U;
    CHECK(!ng_text_init(&U, NULL, 2.0f, ui->data, mono->data), "the 2x atlas bakes on the live curve");
    CHECK(U.gammaV == NG_GAMMA, "the 2x atlas starts on the dark curve (th_pal is dark in the stub)");
    CHECK(!ng_text_set_gamma(&U, NG_GAMMA_LIGHT, ui->data, mono->data), "the 2x re-bake succeeds");
    for (int i = 0; i < U.faces[NG_FONT_UI].nsizes; i++)
        CHECK(U.faces[NG_FONT_UI].sizes[i] == 2 * U.faces[NG_FONT_UI].base[i],
              "the re-baked 2x face still bakes %d px at 2x", U.faces[NG_FONT_UI].base[i]);
    ng_text_free(&U);

    /* not ready means not re-bakeable, loudly */
    ng_text Z;
    memset(&Z, 0, sizeof Z);
    CHECK(ng_text_set_gamma(&Z, NG_GAMMA_LIGHT, ui->data, mono->data) == 1,
          "a text that was never initialized refuses the re-bake");
}

int main(void) {
    const ng_res* ui = ng_res_font_ui();
    const ng_res* mono = ng_res_font_mono();
    CHECK(ui && ui->len > 0 && mono && mono->len > 0, "embedded fonts unpacked: %s", ng_res_error());
    if (!ui || !mono) return 1;
    if (ng_text_init(&T, NULL, 1.0f, ui->data, mono->data)) { printf("text init failed\n"); return 1; }
    test_metrics();
    test_sizes();
    test_widths();
    test_tabs();
    test_hit_x();
    test_scale();
    test_gamma();
    ng_text_free(&T);
    ng_res_release();   /* the inflated fonts are ours until here */
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}

/*
  test_atlas.c - the invariant that makes it safe to shrink the embedded fonts.

  The faces in res/ are only ever used to bake a glyph atlas at startup, so what
  must survive subsetting, recompression or a different stb build is the
  *rasterized result*, not the file. Two digests are printed per face:

    FONT   - for every size and codepoint the atlases bake: advance, bitmap size,
             offsets and the sum of coverage bytes, rasterized straight from the
             TTF through stb_truetype, independent of how ng_text.h packs
             anything. Match => the font still draws the same pixels.
    ATLAS  - what ng_text.h actually produced: per size the line metrics and tab
             advance, per glyph the atlas rectangle, placement offsets, advance
             and the `present` flag. Match => the atlas the GPU gets is byte for
             byte the one the screenshot hashes were taken with.

  `make test` diffs the DIGEST lines against test/atlas.sha, recorded from the
  unmodified upstream fonts (`make atlas` prints them on their own); a glyph a
  subsetter dropped shows up as a changed digest, not a mystery hole in the UI.
  Baking runs without a GPU (gpu == NULL keeps everything on the CPU), so this is
  a plain unit test and runs under ASan.
*/
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ng_common.h"
#include "ng_config.h"
#define NG_RES_IMPL
#include "ng_res.h"
#define NG_TEXT_IMPL
#include "ng_text.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------ digest ------ */
typedef struct { unsigned long long h; } dig;
static void dig_byte(dig* d, int b) {
    d->h = (d->h ^ (unsigned long long)(unsigned char)b) * 1099511628211ULL;
}
/* floats are quantised to 1/1000 px so that a last-ulp difference from a
   different compiler or optimisation level is not mistaken for a font change */
static void dig_fixed(dig* d, double v) {
    int q = (int)(v * 1000.0 + (v < 0 ? -0.5 : 0.5));
    dig_byte(d, q); dig_byte(d, q >> 8); dig_byte(d, q >> 16); dig_byte(d, q >> 24);
}
static void dig_int(dig* d, int v) {
    dig_byte(d, v); dig_byte(d, v >> 8); dig_byte(d, v >> 16); dig_byte(d, v >> 24);
}

/* codepoints the atlases bake, in bake order: the same ranges ng_text.h uses */
typedef struct { int cps[512]; int n; } cpset;
static void cps_fill(cpset* s) {
    int nr = (int)(sizeof(ng_ranges_common) / sizeof(ng_ranges_common[0]));
    s->n = 0;
    for (int r = 0; r < nr; r++)
        for (int i = 0; i < ng_ranges_common[r].count; i++)
            if (s->n < 512) s->cps[s->n++] = ng_ranges_common[r].start + i;
}

/* rasterize every baked codepoint at every size directly from the TTF */
static unsigned long long font_digest(const unsigned char* ttf, const int* sizes, int nsizes) {
    dig d = { 1469598103934665603ULL };
    stbtt_fontinfo fi;
    if (!stbtt_InitFont(&fi, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) return 0;
    cpset cs; cps_fill(&cs);
    for (int s = 0; s < nsizes; s++) {
        float scale = stbtt_ScaleForMappingEmToPixels(&fi, (float)sizes[s]);
        int asc = 0, desc = 0, gap = 0;
        stbtt_GetFontVMetrics(&fi, &asc, &desc, &gap);
        dig_byte(&d, 'S'); dig_int(&d, sizes[s]);
        dig_fixed(&d, scale * asc); dig_fixed(&d, scale * desc);
        for (int i = 0; i < cs.n; i++) {
            int w = 0, h = 0, xo = 0, yo = 0;
            unsigned char* bmp = stbtt_GetCodepointBitmap(&fi, scale, scale, cs.cps[i],
                                                          &w, &h, &xo, &yo);
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&fi, cs.cps[i], &adv, &lsb);
            int ink = 0;
            if (bmp) { for (int p = 0; p < w * h; p++) ink += bmp[p]; free(bmp); }
            dig_int(&d, cs.cps[i]);
            dig_fixed(&d, scale * adv);
            dig_int(&d, w); dig_int(&d, h); dig_int(&d, xo); dig_int(&d, yo);
            dig_int(&d, ink);
        }
    }
    return d.h;
}

/* what ng_text.h produced for the GPU */
static unsigned long long atlas_digest(const ng_face* f) {
    dig d = { 1469598103934665603ULL };
    dig_int(&d, f->ncp); dig_int(&d, f->atlasW); dig_int(&d, f->atlasH);
    for (int s = 0; s < f->nsizes; s++) {
        const ng_fsize* fs = &f->fs[s];
        dig_byte(&d, 'S');
        dig_fixed(&d, fs->em); dig_fixed(&d, fs->ascent); dig_fixed(&d, fs->descent);
        dig_fixed(&d, fs->height); dig_int(&d, fs->tabAdv);
        for (int g = 0; g < f->ncp; g++) {
            const ng_glyph* gl = &fs->glyphs[g];
            dig_int(&d, gl->x); dig_int(&d, gl->y); dig_int(&d, gl->w); dig_int(&d, gl->h);
            dig_fixed(&d, gl->xoff); dig_fixed(&d, gl->yoff); dig_fixed(&d, gl->xadvance);
            dig_byte(&d, gl->present);
        }
    }
    return d.h;
}

static unsigned char* read_file(const char* path, int* len) {
    FILE* f = fopen(path, "rb");
    if (!f) { printf("cannot read %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char* b = (unsigned char*)malloc((size_t)n ? (size_t)n : 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f); *len = (int)n; return b;
}

int main(int argc, char** argv) {
    ng_text T;
    const ng_res* emb_u = ng_res_font_ui();
    const ng_res* emb_m = ng_res_font_mono();
    CHECK(emb_u && emb_u->data, "UI face unpacked from the resource table: %s", ng_res_error());
    CHECK(emb_m && emb_m->data, "mono face unpacked from the resource table: %s", ng_res_error());
    ng_res fu0 = emb_u ? *emb_u : (ng_res){ NULL, 0 };
    ng_res fm0 = emb_m ? *emb_m : (ng_res){ NULL, 0 };
    const ng_res *fu = &fu0, *fm = &fm0;
    if (!fu->data || !fm->data) return 1;

    /* optional A/B: hash faces read straight from disk instead of the embedded
       ones - how a candidate subset is checked against the file it came from */
    unsigned char *gui = NULL, *gmon = NULL;
    if (argc == 3) {
        int a = 0, b = 0;
        gui = read_file(argv[1], &a); gmon = read_file(argv[2], &b);
        if (!gui || !gmon) return 1;
        fu0 = (ng_res){ gui, a }; fm0 = (ng_res){ gmon, b };
    }

    CHECK(!ng_text_init(&T, NULL, 1.0f, fu->data, fm->data), "atlas bake succeeds");
    if (!T.ready) { printf("text init failed\n"); return 1; }

    int uis[] = NG_UI_SIZES, mons[] = NG_MONO_SIZES;
    unsigned long long fu_font = font_digest(fu->data, uis, NG_UI_NSIZES);
    unsigned long long fm_font = font_digest(fm->data, mons, NG_MONO_NSIZES);

    printf("# %-6s %s %d bytes, atlas %dx%d\n", "info", T.faces[NG_FONT_UI].name, fu->len,
           T.faces[NG_FONT_UI].atlasW, T.faces[NG_FONT_UI].atlasH);
    printf("# %-6s %s %d bytes, atlas %dx%d\n", "info", T.faces[NG_FONT_MONO].name, fm->len,
           T.faces[NG_FONT_MONO].atlasW, T.faces[NG_FONT_MONO].atlasH);
    printf("DIGEST FONT  %s %016llx\n", T.faces[NG_FONT_UI].name, fu_font);
    printf("DIGEST ATLAS %s %016llx\n", T.faces[NG_FONT_UI].name, atlas_digest(&T.faces[NG_FONT_UI]));
    printf("DIGEST FONT  %s %016llx\n", T.faces[NG_FONT_MONO].name, fm_font);
    printf("DIGEST ATLAS %s %016llx\n", T.faces[NG_FONT_MONO].name, atlas_digest(&T.faces[NG_FONT_MONO]));

    /* the two faces must still cover everything the console draws */
    for (int i = 0; i < NG_FONT_MAX; i++) {
        const ng_face* f = &T.faces[i];
        if (!f->ncp) continue;
        int present = 0;
        for (int g = 0; g < f->ncp; g++) if (f->fs[0].glyphs[g].present) present++;
        CHECK(present > 300, "%s: %d of %d codepoints have a glyph at size %d",
              f->name, present, f->ncp, f->sizes[0]);
    }

    ng_text_free(&T);
    ng_res_release();
    if (gui) free(gui);
    if (gmon) free(gmon);
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}

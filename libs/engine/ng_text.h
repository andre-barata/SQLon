/*
  ng_text.h : font loading + sub-pixel text rendering for SQLon.

  Method:
    * stb_truetype bakes a glyph pack per font size, horizontally oversampled x3
      (NG_ATLAS_SAMPLES) with stb's prefilter: every glyph exists in 3 sub-pixel
      phases (aligned to the 1st/2nd/3rd sample).
    * the phases are copied into a per-face RGB atlas; each glyph is stored 6 times:
      3 phases normal (coverage) + 3 phases inverted (1-coverage). One pixel of a
      phase block is three sub-samples wide and R, G, B are those sub-samples: the
      coverage of one pixel on an RGB panel, channel by channel. That makes
      sub-pixel placement visible (coloured fringes on stem edges) and keeps 1px
      stems solid at every phase.
    * a gamma table is applied while copying. It is a runtime value, not a
      constant: NG_GAMMA (1.8) for the dark scheme, NG_GAMMA_LIGHT
      for the light one - the dark exponent blended NG_GAMMA_LIGHT_MIX of the way
      toward the mirror's (th_gamma() in ng_config.h).
      The table is built once per bake - at init and on a theme switch via
      ng_text_set_gamma - never per frame.
    * drawing a glyph = 2 quads: inverted copy blended MOD (dst *= src), normal
      copy blended ADD (dst += src*textColor) - exact coverage blending with no
      alpha blending - plus the sub-pixel phase from the pen's fractional x.
    * text is drawn from UTF-8 (getCodepoint/getCodepointSize helpers).

  Single header: define NG_TEXT_IMPL in exactly one translation unit.
  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_TEXT_H
#define NG_TEXT_H

#include "ng_config.h"
#include "ng_gpu.h"

#define NG_FONT_MAX        4
#define NG_RANGE_MAX       8

typedef struct ng_range { int start, count; } ng_range;

typedef struct ng_glyph {
    unsigned short x, y, w, h;   /* atlas region of phase 0 / normal, in DEVICE px */
    float lw, lh;                /* the same region as it is drawn, in LOGICAL px  */
    float xoff, yoff;            /* dest offsets relative to the pen (logical px) */
    float xadvance;              /* logical px */
    unsigned char present;       /* 0 = not in the atlas (draw blank) */
} ng_glyph;

typedef struct ng_fsize {
    float em;                            /* the size this entry was BAKED at, device px */
    float ascent, descent, height;       /* logical px; height = ascent + descent */
    int tabAdv;                          /* logical px between tab stops */
    ng_glyph* glyphs;                  /* ncp entries */
} ng_fsize;

typedef struct ng_face {
    const char* name;
    const unsigned char* ttf;
    ng_range ranges[NG_RANGE_MAX];
    int nranges, ncp;
    /* `base` is the list a person sets a size with (Ctrl and + walk it); `sizes` is
       the same list in device pixels, which is what the atlas is baked at. They are
       the same numbers while the scale is 1, and they stop being the same the moment
       the monitor says otherwise. */
    int base[16], sizes[16], nsizes;
    ng_fsize* fs;              /* nsizes entries */
    ng_tex tex;
    int atlasW, atlasH;
} ng_face;

typedef struct ng_text {
    ng_gpu* gpu;
    float scale;                 /* device px per logical px (1.0 = a 96 dpi screen) */
    ng_face faces[NG_FONT_MAX];
    unsigned char gamma[256];
    double gammaV;               /* the curve gamma[] was built at: the value the
                                    live atlas was baked with. ng_text_set_gamma
                                    skips a curve the atlas already holds. */
    int ready;
} ng_text;

/* ------------------------------------------------------------------ api ---- */
/* loads/bakes every face into a GPU atlas. returns 0 on success. The curve is the
   live scheme's (th_gamma()): dark bakes NG_GAMMA, light its blend NG_GAMMA_LIGHT,
   so a bake - startup, DPI rescale, or theme switch - always matches the palette. */
int  ng_text_init(ng_text* t, ng_gpu* gpu, float scale,
                    const unsigned char* ttfUI, const unsigned char* ttfMono);
void ng_text_free(ng_text* t);
/* The theme-switch re-bake: rebuild the gamma table at `gamma`, re-bake every
   face at the CURRENT device scale, drop the old atlas textures and upload the
   new ones. One-off - a theme switch, never a frame. The font bytes are borrowed
   for the bake only, exactly as ng_text_init takes them (the caller re-fetches
   them from ng_res and releases after). Asking for the curve the atlas already
   holds is a no-op, so the trigger that fires on every Options OK re-bakes only
   when the scheme really moved. Returns 0 on success. */
int  ng_text_set_gamma(ng_text* t, double gamma,
                         const unsigned char* ttfUI, const unsigned char* ttfMono);

/* UTF-8 helpers */
int   ng_utf8_size(const unsigned char* s);
unsigned int ng_utf8_decode(const unsigned char* s, int size);

/* measures one line of text (stops at \n or maxW). maxW<=0 = unlimited */
int  ng_text_width(ng_text* t, int faceIdx, int em, const char* s, int maxW);
/* pen travel after the string (>= width): use for layout/column sizing */
int  ng_text_advance(ng_text* t, int faceIdx, int em, const char* s, int maxW);
/* line height in px for a size, or 0 if that size is not available */
int  ng_text_line_height(ng_text* t, int faceIdx, int em);
int  ng_text_ascent(ng_text* t, int faceIdx, int em);
/* draws one line; y is the top of the line box; returns the pen x after the text.
   Stops as soon as the pen passes x+maxW (maxW<=0 = unlimited). */
float ng_text_draw(ng_gpu* gpu, ng_text* t, int faceIdx, int em,
                     float x, float y, const char* s, ng_color fg, int maxW);
/* finds the byte offset in a UTF-8 line for a target pixel x (for mouse text selection) */
int  ng_text_hit_x(ng_text* t, int faceIdx, int em, const char* s, float x);
/* advance of the single codepoint at s, given the current pen position (tabs
   snap to stops). bytesUsed returns its UTF-8 length. Used by the editor to map
   caret <-> pixel x exactly the way drawing and hit testing do. */
float ng_text_pen_advance(ng_text* t, int faceIdx, int em, const char* s, float pen, int* bytesUsed);
/* draws one line with a colour per run kind (syntax highlighting). runs[] is
   indexed by codepoint over the whole document: runBase is this line's first
   codepoint, runCount the size of the array. runColor[] maps RUN_* to a colour.
   Returns the pen x after the text. */
float ng_text_draw_rich(ng_gpu* gpu, ng_text* t, int faceIdx, int em,
                          float x, float yTop, const char* cs, int byteLen,
                          const int* runs, int runBase, int runCount,
                          const ng_color* runColor, ng_color fallback, int maxW);
/* the size list, asked as a question rather than drawn: is `em` one of the sizes this
   face really holds, and what is the next one in direction dir. The app's font stepper
   and the stats dump call these from their own TU, so they are exported like the rest
   of the module (defined under NG_TEXT_IMPL below). */
int  ng_text_has_size(ng_text* t, int faceIdx, int em);
int  ng_text_step_size(ng_text* t, int faceIdx, int em, int dir);

#endif /* NG_TEXT_H */

/* ------------------------------------------------------------ implementation - */
#ifdef NG_TEXT_IMPL
#ifndef NG_TEXT_IMPL_DONE
#define NG_TEXT_IMPL_DONE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define STB_RECT_PACK_IMPLEMENTATION
#include "stb/stb_rect_pack.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"

/* codepoint ranges baked in the atlases */
static const ng_range ng_ranges_common[] = {
    { 0x0020, 95 },    /* ASCII printable                */
    { 0x00A0, 96 },    /* Latin-1 Supplement             */
    { 0x2010, 76 },    /* general punctuation (endash emdash quotes ellipsis bullet) */
    { 0x20AC, 1 },     /* euro sign (AltGr on DE layout) */
    { 0x2190, 44 },    /* arrows                         */
    { 0x2500, 77 },    /* box drawing (grid lines)       */
};

int ng_utf8_size(const unsigned char* s) {
    if (s[0] < 0x80) return 1;
    else if (s[0] < 0xE0) return 2;
    else if (s[0] < 0xF0) return 3;
    else if (s[0] < 0xF8) return 4;
    return 0;
}
unsigned int ng_utf8_decode(const unsigned char* s, int size) {
    unsigned int cp;
    switch (size) {
        case 1: cp = s[0] & 0x7F; break;
        case 2: cp = s[0] & 0x1F; break;
        case 3: cp = s[0] & 0x0F; break;
        case 4: cp = s[0] & 0x07; break;
        default: return ' ';
    }
    for (int i = 1; i < size; ++i) cp = (cp << 6) | (unsigned)(s[i] & 0x3F);
    return cp;
}

static int face_cp_index(ng_face* f, int cp) {
    int base = 0;
    for (int i = 0; i < f->nranges; i++) {
        if (cp >= f->ranges[i].start && cp < f->ranges[i].start + f->ranges[i].count)
            return base + cp - f->ranges[i].start;
        base += f->ranges[i].count;
    }
    return -1;
}

/* ---------------------------------------------------------------- baking ---- */
/* The coverage curve, built at `gamma`: pow(i, 1/gamma) scaled so 255 stays 255.
   Dark bakes 1/NG_GAMMA (a concave lift: edges fatten on the dark paper); light
   bakes 1/NG_GAMMA_LIGHT, the dark exponent blended NG_GAMMA_LIGHT_MIX of the
   way toward the mirror's (the halo tightens on paper - half of the mirror's
   trim, short of the full curve's). Same 256 entries, same formula, one runtime
   value - the atlas is the only thing that reads it, and it reads it while
   copying, at bake time. */
static void text_gamma_build(ng_text* t, double gamma) {
    for (int i = 0; i < 256; i++)
        t->gamma[i] = (unsigned char)(pow((double)i, 1.0 / gamma) *
                                      (256.0 / pow(256.0, 1.0 / gamma)));
}

static int face_bake(ng_text* t, ng_face* f) {
    stbtt_fontinfo fi;
    if (!stbtt_InitFont(&fi, f->ttf, stbtt_GetFontOffsetForIndex(f->ttf, 0))) return 1;

    int packW = NG_ATLAS_WIDTH, packH = NG_ATLAS_HEIGHT;
    unsigned char* pack = (unsigned char*)malloc((size_t)packW * (size_t)packH);
    if (!pack) return 1;

    /* 1024 columns of glyphs is enough for one face at one inch per 96 pixels; a 2x
       face is the same glyphs twice as wide, so the shelf runs out more than twice as
       often and the atlas grows to a height no driver promises. Columns double with
       the scale, keeping the height near what it was. */
    int atlasW = t->scale > 1.0f ? 2048 : 1024, atlasH = 1024;
    /* The atlas is RGB, not greyscale: one destination pixel of a glyph is
       NG_ATLAS_SAMPLES sub-samples wide, and its R, G and B channels carry those
       sub-samples in physical left-to-right order. That is the whole point of the
       3x oversampling - a glyph can then sit at a third-of-a-pixel offset without
       any blur. Folded into a single grey channel it would only be a soft
       approximation of itself. */
    const int ch = NG_ATLAS_SAMPLES;
    unsigned char* atlas = (unsigned char*)malloc((size_t)atlasW * (size_t)atlasH * (size_t)ch);
    if (!atlas) { free(pack); return 1; }
    memset(atlas, 0, (size_t)atlasW * (size_t)atlasH * (size_t)ch);
    int ax = 0, ay = 0, rowMax = 0;

    f->fs = (ng_fsize*)calloc((size_t)f->nsizes, sizeof(ng_fsize));
    int maxGlyphs = f->ncp;

    const float S = t->scale > 0.0f ? t->scale : 1.0f;
    for (int si = 0; si < f->nsizes; si++) {
        /* The atlas is baked at the size the pixels really are. A 13 px label on a
           2x monitor is 26 device pixels tall, and asking for 13 and letting the
           shader stretch it is the blur every scaled desktop calls "the font is
           fuzzy". Everything read back out of here is divided by S again, because
           the layout works in logical pixels and the shader multiplies them. */
        f->sizes[si] = (int)(f->base[si] * S + 0.5f);
        if (f->sizes[si] < 1) f->sizes[si] = 1;
        float em = (float)f->sizes[si];
        ng_fsize* fsz = &f->fs[si];
        fsz->em = em;
        /* 'em' is a true em (same physical size in every face): stb's pack API is
           fed a NEGATIVE size, which maps 1 em to that many pixels */
        int uasc, udsc, ugap;
        stbtt_GetFontVMetrics(&fi, &uasc, &udsc, &ugap);
        float scale_em = stbtt_ScaleForMappingEmToPixels(&fi, em);
        float asc_units = (float)uasc * scale_em, desc_units = (float)udsc * scale_em;
        fsz->ascent = asc_units; fsz->descent = -desc_units;
        fsz->height = asc_units - desc_units;
        fsz->glyphs = (ng_glyph*)calloc((size_t)maxGlyphs, sizeof(ng_glyph));
        int inkTop = 0, inkBot = 0;   /* real ink extents, relative to the baseline */

        stbtt_pack_context pc;
        memset(pack, 0, (size_t)packW * (size_t)packH);
        if (!stbtt_PackBegin(&pc, pack, packW, packH, packW, NG_ATLAS_SAMPLES, NULL)) { free(pack); return 1; }
        stbtt_PackSetOversampling(&pc, NG_ATLAS_SAMPLES, 1);
        /* note: stbtt_PackSetSkipMissingCodepoints() makes PackFontRange() FAIL on a
           missing codepoint instead of skipping it, so we leave it off */
        int base = 0;
        for (int ri = 0; ri < f->nranges; ri++) {
            stbtt_packedchar pcs[256];
            int cnt = f->ranges[ri].count;
            if (cnt > 256) cnt = 256;      /* ranges are kept <= 256 by design */
            memset(pcs, 0, sizeof(pcs));
            if (!stbtt_PackFontRange(&pc, f->ttf, 0, -em, f->ranges[ri].start, cnt, pcs)) {
                fprintf(stderr, "SQLon: glyph pack failed for '%s' em=%d range U+%04X\n",
                        f->name, f->sizes[si], f->ranges[ri].start);
                stbtt_PackEnd(&pc);
                free(pack);
                return 1;
            }
            for (int ci = 0; ci < cnt; ci++, base++) {
                stbtt_packedchar* p = &pcs[ci];
                ng_glyph* g = &fsz->glyphs[base];
                int sw = p->x1 - p->x0, sh = p->y1 - p->y0;
                g->xoff = p->xoff / S; g->yoff = p->yoff / S; g->xadvance = p->xadvance / S;
                if (sh <= 0 || sw <= 0) continue;         /* space-like glyph */
                /* sw counts SUB-samples; the glyph occupies ceil(sw/3) pixels - a
                   floor here shaves the right-hand column off most glyphs. */
                int wpx = (sw + NG_ATLAS_SAMPLES - 1) / NG_ATLAS_SAMPLES;
                /* shelf-pack one slot holding 6 stacked blocks (3 phases + 3 inverted) */
                int slotW = wpx + 1, slotH = 6 * sh + 1;
                if (ax + slotW > atlasW) { ax = 0; ay += rowMax; rowMax = 0; }
                while (ay + slotH > atlasH) {
                    int nh = atlasH * 2;
                    unsigned char* na = (unsigned char*)realloc(atlas, (size_t)atlasW * (size_t)nh * (size_t)ch);
                    if (!na) { free(pack); return 1; }
                    memset(na + (size_t)atlasW * (size_t)atlasH * (size_t)ch, 0,
                           (size_t)atlasW * (size_t)(nh - atlasH) * (size_t)ch);
                    atlas = na; atlasH = nh;
                }
                g->x = (unsigned short)ax; g->y = (unsigned short)ay;
                g->w = (unsigned short)wpx; g->h = (unsigned short)sh;
                g->lw = (float)wpx / S; g->lh = (float)sh / S;
                g->present = 1;
                /* line metrics come from the "text" ranges only: box-drawing and
                   arrow glyphs deliberately overshoot the em box */
                int cpv = f->ranges[ri].start + ci;
                if (cpv < 0x2000) {
                    if ((int)(p->yoff) < inkTop) inkTop = (int)p->yoff;
                    if ((int)(p->yoff + (float)sh) > inkBot) inkBot = (int)(p->yoff + (float)sh);
                }
                for (int pph = 0; pph < NG_ATLAS_SAMPLES; pph++) {
                    for (int r = 0; r < sh; r++) {
                        /* Phase pph samples the pack pph sub-samples EARLIER, not later:
                           the pen has moved right by pph/3 px, so the window landing on one
                           destination pixel must start pph sub-samples to the left to cover
                           the same ink. The other sign moves glyphs against the pen -
                           measured by drawing a stem and reading the ink back off
                           the framebuffer. */
                        const unsigned char* src = pack + (size_t)(p->y0 + r) * (size_t)packW + p->x0 - pph;
                        unsigned char* dn = atlas + ((size_t)(ay + pph * sh + r) * (size_t)atlasW + (size_t)ax) * (size_t)ch;
                        unsigned char* dv = atlas + ((size_t)(ay + (NG_ATLAS_SAMPLES + pph) * sh + r) * (size_t)atlasW + (size_t)ax) * (size_t)ch;
                        for (int c = 0; c < wpx; c++) {
                            /* channel k of pixel c is sub-sample 3c+k of this phase.
                               Taking one sub-sample for the whole pixel makes 1px
                               stems such as 'i' and 'l' vanish at some phases; taking
                               their mean throws the sub-pixel information away and
                               gives soft grey text. This keeps both. */
                            for (int k = 0; k < ch; k++) {
                                int sidx = 3 * c + k;              /* from x0 - pph */
                                int col = sidx - pph;              /* from x0: 0..sw-1 */
                                unsigned char v = (col >= 0 && col < sw) ? t->gamma[src[sidx]] : 0;
                                /* k counts sub-samples left to right; on a BGR matrix
                                   the leftmost one is the blue sub-pixel */
                                int chan = NG_SUBPIX_BGR ? (ch - 1 - k) : k;
                                dn[c * ch + chan] = v;
                                dv[c * ch + chan] = (unsigned char)(255 - v);
                            }
                        }
                    }
                }
                ax += slotW;
                if (slotH > rowMax) rowMax = slotH;
            }
        }
        stbtt_PackEnd(&pc);
        /* use the real ink box for line metrics: rows are tight and never clipped.
           ascent = px above the baseline, descent = px below it (both positive) */
        if (inkTop < 0) fsz->ascent = (float)(-inkTop) / S;
        if (inkBot > 0) fsz->descent = (float)inkBot / S;
        fsz->height = fsz->ascent + fsz->descent;
        /* tab stops are measured in spaces of this very size */
        int sIdx = face_cp_index(f, ' ');
        float spaceAdv = (sIdx >= 0 && sIdx < f->ncp) ? fsz->glyphs[sIdx].xadvance : 0.0f;
        if (spaceAdv <= 0.0f) spaceAdv = em * 0.5f / S;
        fsz->tabAdv = (int)(spaceAdv * NG_TAB_STOPS + 0.5f);
    }
    free(pack);

    f->atlasW = atlasW; f->atlasH = atlasH;
    if (getenv("NG_DUMP_ATLAS")) {   /* debug aid: dumps the raw atlas as a PPM */
        char path[256];
        snprintf(path, sizeof(path), "atlas_%s.ppm", f->name);
        FILE* df = fopen(path, "wb");
        if (df) {
            fprintf(df, "P6\n%d %d\n255\n", atlasW, atlasH);
            fwrite(atlas, 1, (size_t)atlasW * (size_t)atlasH * (size_t)ch, df);
            fclose(df);
            fprintf(stderr, "SQLon: dumped %s (%dx%d)\n", path, atlasW, atlasH);
        }
    }
    if (!t->gpu) { free(atlas); return 0; }
    f->tex = ng_gpu_upload(t->gpu, atlasW, atlasH, atlas, ch);
    free(atlas);
    if (!f->tex) return 1;
    fprintf(stderr, "SQLon: font '%s' atlas %dx%d (%d glyphs/size, %d sizes)\n",
            f->name, atlasW, atlasH, f->ncp, f->nsizes);
    return 0;
}

int ng_text_init(ng_text* t, ng_gpu* gpu, float scale, const unsigned char* ttfUI, const unsigned char* ttfMono) {
    memset(t, 0, sizeof(*t));
    t->gpu = gpu;
    /* the scale the atlas is baked for; set it before calling this. Every size the
       app later asks for is multiplied by it, so a 13 px label asks for a 26 px
       glyph on a 2x monitor and gets one it did not have to stretch. */
    t->scale = scale > 0.0f ? scale : 1.0f;
    double g = th_gamma();
    text_gamma_build(t, g);
    t->gammaV = g;

    int uis[] = NG_UI_SIZES, monos[] = NG_MONO_SIZES;

    t->faces[NG_FONT_UI].name = "OpenSans";
    t->faces[NG_FONT_UI].ttf = ttfUI;
    t->faces[NG_FONT_UI].nsizes = NG_UI_NSIZES;
    for (int i = 0; i < NG_UI_NSIZES; i++) t->faces[NG_FONT_UI].base[i] = uis[i];
    t->faces[NG_FONT_UI].nranges = (int)(sizeof(ng_ranges_common) / sizeof(ng_ranges_common[0]));
    for (int i = 0; i < t->faces[NG_FONT_UI].nranges; i++) t->faces[NG_FONT_UI].ranges[i] = ng_ranges_common[i];

    t->faces[NG_FONT_MONO].name = "JetBrainsMono";
    t->faces[NG_FONT_MONO].ttf = ttfMono;
    t->faces[NG_FONT_MONO].nsizes = NG_MONO_NSIZES;
    for (int i = 0; i < NG_MONO_NSIZES; i++) t->faces[NG_FONT_MONO].base[i] = monos[i];
    t->faces[NG_FONT_MONO].nranges = (int)(sizeof(ng_ranges_common) / sizeof(ng_ranges_common[0]));
    for (int i = 0; i < t->faces[NG_FONT_MONO].nranges; i++) t->faces[NG_FONT_MONO].ranges[i] = ng_ranges_common[i];

    for (int i = 0; i < NG_FONT_MAX; i++)
        if (t->faces[i].ttf) {
            int n = 0;
            for (int r = 0; r < t->faces[i].nranges; r++) n += t->faces[i].ranges[r].count;
            t->faces[i].ncp = n;
            if (face_bake(t, &t->faces[i])) return 1;
        }
    /* The TTF bytes are owned by ng_res.h and are only borrowed for baking. Nothing
       in here reads them again, so drop the pointers: after ng_res_release()
       they would dangle, and a dangling pointer is easier to catch when the
       place that could use it is obviously empty. */
    for (int i = 0; i < NG_FONT_MAX; i++) t->faces[i].ttf = NULL;
    t->ready = 1;
    return 0;
}

void ng_text_free(ng_text* t) {
    for (int i = 0; i < NG_FONT_MAX; i++) {
        ng_face* f = &t->faces[i];
        if (f->tex) ng_gpu_drop(t->gpu, f->tex);
        if (f->fs) {
            for (int s = 0; s < f->nsizes; s++) free(f->fs[s].glyphs);
            free(f->fs);
            f->fs = NULL;
        }
        f->tex = 0;
    }
    t->ready = 0;
}

int ng_text_set_gamma(ng_text* t, double gamma,
                      const unsigned char* ttfUI, const unsigned char* ttfMono) {
    if (!t->ready) return 1;
    /* The trigger that fires on every Options OK lands here even when the scheme
       did not move: re-baking on a curve the atlas already holds would throw
       away two atlases and re-upload them for identical pixels. */
    if (gamma == t->gammaV) return 0;
    /* The bytes each face was baked from, re-borrowed for this bake: init dropped
       its pointers when the host handed the resource cache back, and the caller
       fetches them again (ng_res unpacks on demand; nothing but the bake reads
       them). A face that was never baked (no fs) has nothing to re-bake and is
       skipped; a face that was baked with missing bytes is refused. */
    const unsigned char* src[NG_FONT_MAX];
    for (int i = 0; i < NG_FONT_MAX; i++) src[i] = NULL;
    if (t->faces[NG_FONT_UI].fs)   src[NG_FONT_UI]   = ttfUI;
    if (t->faces[NG_FONT_MONO].fs) src[NG_FONT_MONO] = ttfMono;
    for (int i = 0; i < NG_FONT_MAX; i++)
        if (t->faces[i].fs && !src[i]) return 1;
    text_gamma_build(t, gamma);
    for (int i = 0; i < NG_FONT_MAX; i++) {
        ng_face* f = &t->faces[i];
        if (!f->fs) continue;
        /* the old atlas goes before the new one is baked: the bake uploads a
           fresh texture over f->tex, and the old handle would leak */
        if (f->tex && t->gpu) { ng_gpu_drop(t->gpu, f->tex); f->tex = 0; }
        for (int s = 0; s < f->nsizes; s++) free(f->fs[s].glyphs);
        free(f->fs);
        f->fs = NULL;
        f->ttf = src[i];
        if (face_bake(t, f)) return 1;
    }
    /* gammaV is the claim that the LIVE atlas holds this curve; it moves only
       once every face is re-baked on it. */
    t->gammaV = gamma;
    return 0;
}

/* The size a draw is asked for is logical; the table holds baked device sizes. */
static int text_dev_em(ng_text* t, int em) {
    float s = t->scale > 0.0f ? t->scale : 1.0f;
    return (int)(em * s + 0.5f);
}

static ng_fsize* find_size(ng_text* t, int faceIdx, int em) {
    ng_face* f = &t->faces[faceIdx];
    em = text_dev_em(t, em);
    for (int i = 0; i < f->nsizes; i++)
        if (f->sizes[i] == em) return &f->fs[i];
    /* fall back to the closest available size */
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < f->nsizes; i++) {
        int d = f->sizes[i] > em ? f->sizes[i] - em : em - f->sizes[i];
        if (d < bd) { bd = d; best = i; }
    }
    return f->nsizes ? &f->fs[best] : NULL;
}

/* Is `em` one of the sizes this face really holds? find_size() answers any request by
   drawing the nearest size it has - right for a label, wrong for a control that shows
   you a number (ask for 15 px, get 14). Anything the user can set a size with must walk
   this list rather than count pixels, and a compile-time default that is not on the
   list is a default quietly not what it says. */
int ng_text_has_size(ng_text* t, int faceIdx, int em) {
    ng_face* f = &t->faces[faceIdx];
    for (int i = 0; i < f->nsizes; i++) if (f->base[i] == em) return 1;
    return 0;
}

/* The next size this face holds in direction `dir` (+1 larger, -1 smaller), or
   `em` unchanged when there is none - the ends of the list are where stepping
   stops. It does not wrap around to the other end of a list the user did not ask
   to jump across. */
int ng_text_step_size(ng_text* t, int faceIdx, int em, int dir) {
    ng_face* f = &t->faces[faceIdx];
    int best = -1;
    for (int i = 0; i < f->nsizes; i++) {
        int s = f->base[i];
        if (dir > 0 ? s <= em : s >= em) continue;
        if (best < 0 || (dir > 0 ? s < best : s > best)) best = s;
    }
    return best < 0 ? em : best;
}

int ng_text_line_height(ng_text* t, int faceIdx, int em) {
    ng_fsize* f = find_size(t, faceIdx, em);
    return f ? (int)(f->height + 0.5f) : 0;
}
int ng_text_ascent(ng_text* t, int faceIdx, int em) {
    ng_fsize* f = find_size(t, faceIdx, em);
    return f ? (int)(f->ascent + 0.5f) : 0;
}

static ng_glyph* glyph_at(ng_face* f, ng_fsize* fsz, unsigned int cp) {
    int idx = face_cp_index(f, (int)cp);
    if (idx < 0 || idx >= f->ncp) idx = face_cp_index(f, ' ');
    if (idx < 0 || idx >= f->ncp) return NULL;
    return &fsz->glyphs[idx];
}

int ng_text_width(ng_text* t, int faceIdx, int em, const char* cs, int maxW) {
    const unsigned char* s = (const unsigned char*)cs;
    ng_face* f = &t->faces[faceIdx];
    ng_fsize* fsz = find_size(t, faceIdx, em);
    if (!fsz) return 0;
    float pen = 0, right = 0;
    while (*s && *s != '\n') {
        int sz = ng_utf8_size(s);
        unsigned int cp = sz > 1 ? ng_utf8_decode(s, sz) : *s;
        if (cp == '\t') {
            pen = (float)(((int)(pen / (float)fsz->tabAdv) + 1) * fsz->tabAdv);
            if (pen > right) right = pen;
            s += sz;
            continue;
        }
        ng_glyph* g = glyph_at(f, fsz, cp);
        if (g) {
            float r = pen + g->xoff + (float)g->w;
            if (r > right) right = r;
            pen += g->xadvance;
            if (maxW > 0 && pen > maxW) break;
        }
        s += sz;
    }
    return (int)(right + 0.5f);
}

int ng_text_advance(ng_text* t, int faceIdx, int em, const char* cs, int maxW) {
    const unsigned char* s = (const unsigned char*)cs;
    ng_face* f = &t->faces[faceIdx];
    ng_fsize* fsz = find_size(t, faceIdx, em);
    if (!fsz) return 0;
    float pen = 0;
    while (*s && *s != '\n') {
        int sz = ng_utf8_size(s);
        unsigned int cp = sz > 1 ? ng_utf8_decode(s, sz) : *s;
        if (cp == '\t') {
            pen = (float)(((int)(pen / (float)fsz->tabAdv) + 1) * fsz->tabAdv);
            s += sz;
            continue;
        }
        ng_glyph* g = glyph_at(f, fsz, cp);
        if (g) pen += g->xadvance;
        s += sz;
        if (maxW > 0 && pen > maxW) break;
    }
    return (int)(pen + 0.5f);
}

/* One glyph of a run: the two quads it needs (inverted + normal) share these. */
typedef struct ng_gd { int ax, sy, w, h; float px, py, lw, lh; ng_color c; } ng_gd;

/* Where a glyph lands. The atlas carries NG_ATLAS_SAMPLES phases for every DEVICE
   pixel, so the phase is chosen from the device position while the quad is left in
   logical pixels for the shader to scale. At scale 1 this is exactly what the code
   always did: floor the pen, take the phase of the part it fell short by. */
static void text_place(float dLogical, float S, float* pos, int* phase) {
    float d = dLogical * S;
    int di = (int)floorf(d);
    int ph = (int)floorf((d - (float)di) * NG_ATLAS_SAMPLES + 0.5f);
    if (ph >= NG_ATLAS_SAMPLES) { di++; ph = 0; }
    *pos = (float)di / S;
    *phase = ph;
}

static void text_emit(ng_gpu* gpu, ng_face* f, const ng_gd* list, int n) {
    if (n <= 0) return;
    ng_color white = {255, 255, 255, 255};
    /* pass 1: inverted coverage blended MOD -> dst *= (1-cov) */
    for (int i = 0; i < n; i++) {
        const ng_gd* q = &list[i];
        ng_gpu_tex(gpu, f->tex, q->ax, q->sy + NG_ATLAS_SAMPLES * q->h, q->w, q->h,
                     q->px, q->py, q->lw, q->lh,
                     white, NG_T_COVERAGE, NG_BLEND_MOD);
    }
    /* pass 2: normal coverage blended ADD  -> dst += cov*color */
    for (int i = 0; i < n; i++) {
        const ng_gd* q = &list[i];
        ng_gpu_tex(gpu, f->tex, q->ax, q->sy, q->w, q->h,
                     q->px, q->py, q->lw, q->lh,
                     q->c, NG_T_COVERAGE, NG_BLEND_ADD);
    }
}

/* One run of text: the walk, the placement, the sub-pixel phase, the two coverage
   batches. Written once because the editor's coloured lines and every window label
   need all of it, and a fix landing in only one of the two entry points below is text
   that draws one way in the editor and another way in a menu.
   The colour comes per codepoint from runColor[runs[runBase + cp]] when runs is given
   (a syntax-coloured line batches per colour, not per glyph), else the single `only`
   colour. byteLen > 0 stops at that many bytes instead of at the NUL. */
static float text_run(ng_gpu* gpu, ng_text* t, int faceIdx, int em,
                      float x, float yTop, const char* cs, int byteLen,
                      const int* runs, int runBase, int runCount,
                      const ng_color* runColor, ng_color only, int maxW) {
    ng_face* f = &t->faces[faceIdx];
    ng_fsize* fsz = find_size(t, faceIdx, em);
    if (!fsz || !f->tex) return x;
    const float S = t->scale > 0.0f ? t->scale : 1.0f;
    float baseline = (float)((int)yTop) + (float)((int)(fsz->ascent + 0.5f));
    float xStart = x;
    /* Glyphs of a single run never overlap, so the run is emitted as two
       batches (all MOD quads, then all ADD quads) instead of one per glyph. */
    ng_gd list[192];
    int n = 0, cpIdx = 0;
    const unsigned char* s = (const unsigned char*)cs;
    const unsigned char* end = (byteLen > 0) ? s + byteLen : NULL;
    while (*s && (!end || s < end)) {
        if (*s == '\n') break;
        int sz = ng_utf8_size(s);
        unsigned int cp = sz > 1 ? ng_utf8_decode(s, sz) : *s;
        if (cp == '\t') {
            x = xStart + (float)(((int)((x - xStart) / (float)fsz->tabAdv) + 1) * fsz->tabAdv);
            s += sz; cpIdx++;
            continue;
        }
        int kind = RUN_PLAIN;
        if (runs) {
            int r = runBase + cpIdx;
            if (r >= 0 && r < runCount) kind = runs[r];
        }
        /* The colour travels with the glyph, in the vertex, so a line that changes
           colour five times is still one pair of batches. Breaking the batch per
           colour would only add draw calls:
           the glyphs of a line never overlap, so the order inside the batch is the
           order they are drawn in either way. */
        ng_color c = (runColor && kind >= 0 && kind < RUN_KINDS) ? runColor[kind] : only;
        ng_glyph* g = glyph_at(f, fsz, cp);
        if (g && g->present) {
            float dx = x + g->xoff;
            int phase, yphase; float px, py;
            text_place(dx, S, &px, &phase);
            text_place(baseline + g->yoff, S, &py, &yphase);   /* rows are never shifted */
            ng_gd* q = &list[n++];
            q->ax = g->x; q->sy = g->y + phase * g->h;
            q->w = g->w; q->h = g->h; q->lw = g->lw; q->lh = g->lh;
            q->px = px; q->py = py; q->c = c;
            if (n == (int)(sizeof(list) / sizeof(list[0]))) { text_emit(gpu, f, list, n); n = 0; }
            if (maxW > 0 && px + g->lw - xStart > maxW) { x += g->xadvance; s += sz; break; }
        }
        x += g ? g->xadvance : 0;
        s += sz; cpIdx++;
    }
    text_emit(gpu, f, list, n);
    return x;
}

float ng_text_draw(ng_gpu* gpu, ng_text* t, int faceIdx, int em,
                     float x, float yTop, const char* cs, ng_color fg, int maxW) {
    return text_run(gpu, t, faceIdx, em, x, yTop, cs, -1,
                    NULL, 0, 0, NULL, fg, maxW);
}

/* Syntax-coloured line: every codepoint carries a run kind (see dat_sql_runs)
   whose colour is looked up in runColor. runs[] is indexed by codepoint in the whole
   document; runBase is the codepoint index where this line starts. byteLen <= 0
   means "until NUL". */
float ng_text_draw_rich(ng_gpu* gpu, ng_text* t, int faceIdx, int em,
                          float x, float yTop, const char* cs, int byteLen,
                          const int* runs, int runBase, int runCount,
                          const ng_color* runColor, ng_color fallback, int maxW) {
    return text_run(gpu, t, faceIdx, em, x, yTop, cs, byteLen,
                    runs, runBase, runCount, runColor, fallback, maxW);
}

float ng_text_pen_advance(ng_text* t, int faceIdx, int em, const char* cs, float pen, int* bytesUsed) {
    ng_face* f = &t->faces[faceIdx];
    ng_fsize* fsz = find_size(t, faceIdx, em);
    const unsigned char* s = (const unsigned char*)cs;
    int sz = ng_utf8_size(s);
    if (bytesUsed) *bytesUsed = sz;
    if (!fsz) return pen + sz * 6;
    unsigned int cp = sz > 1 ? ng_utf8_decode(s, sz) : *s;
    if (cp == '\t') return (float)(((int)(pen / (float)fsz->tabAdv) + 1) * fsz->tabAdv);
    ng_glyph* g = glyph_at(f, fsz, cp);
    return pen + (g ? g->xadvance : 0.0f);
}

int ng_text_hit_x(ng_text* t, int faceIdx, int em, const char* cs, float x) {
    const unsigned char* s = (const unsigned char*)cs;
    ng_face* f = &t->faces[faceIdx];
    ng_fsize* fsz = find_size(t, faceIdx, em);
    if (!fsz) return 0;
    float pen = 0, best = pen - x; if (best < 0) best = -best;
    int byte = 0, bestByte = 0;
    while (*s && *s != '\n') {
        int sz = ng_utf8_size(s);
        unsigned int cp = sz > 1 ? ng_utf8_decode(s, sz) : *s;
        if (cp == '\t') {
            pen = (float)(((int)(pen / (float)fsz->tabAdv) + 1) * fsz->tabAdv);
            byte += sz;
            float d2 = pen - x; if (d2 < 0) d2 = -d2;
            if (d2 <= best) { best = d2; bestByte = byte; }
            s += sz;
            continue;
        }
        ng_glyph* g = glyph_at(f, fsz, cp);
        pen += g ? g->xadvance : 0;
        byte += sz;
        float d = pen - x; if (d < 0) d = -d;
        if (d <= best) { best = d; bestByte = byte; }
        s += sz;
    }
    return bestByte;
}
#endif
#endif

/*
  ng_gpu.h : SQLon's GPU renderer.

  Everything the UI draws goes through this layer: solid / alpha-blended rectangles
  (panels, rows, selection, carets); textured quads (coverage atlases + RGBA sprites)
  with sub-pixel positions; signed-distance rounded rects (buttons, tabs, dialogs)
  with the frost fill the popup surfaces wear; clipping, offscreen
  framebuffers (animations), pixel readback; a debug cursor overlay for the headless
  visual test harness.

  The file is two halves. The PUBLIC half below is backend-independent: it names
  the 26 entry points the UI calls (plus the D3D11-only host hooks below),
  and types that cross the boundary (ng_tex is an opaque handle, never a GL
  name). The IMPLEMENTATION half is the
  batching core — vertex batching, state tracking, clip stack, counters, outline
  overlay, quad emit/reserve — which determines every pixel and is shared by all
  backends. The ~40 low-level GPU calls the core cannot make itself live behind
  the ng_gpu_be_* seam (ng_gpu_be_gl.h for OpenGL, ng_gpu_be_dx11.h for
  Direct3D 11), selected here by SQLO_GPU_D3D11 so exactly one backend is
  compiled into a binary.

  Batching: quads accumulate in a client-side vertex buffer, flushed when the texture,
  sampling mode, blend mode or capacity change.

  Single header: define NG_GPU_IMPL in exactly one translation unit.
  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_GPU_H
#define NG_GPU_H

#define NG_CLIP_STACK 32

#include <stdint.h>
#include "ng_config.h"

/* An opaque texture handle. The value is whatever the backend allocates (a GL
   name today); nothing outside a backend is allowed to look inside it. */
typedef uint32_t ng_tex;

/* blend modes */
enum ng_blend {
    NG_BLEND_NONE = 0,   /* opaque overwrite            */
    NG_BLEND_ALPHA,      /* src_alpha / 1-src_alpha     */
    NG_BLEND_MOD,        /* (ZERO, SRC_COLOR): dst *= src  -> text inverted pass  */
    NG_BLEND_ADD,        /* (ONE, ONE):          dst += src  -> text normal pass  */
    NG_BLEND_PREMUL      /* (ONE, 1-SRC_ALPHA) for premultiplied sprites: the icon sheet
                          stores coverage in every channel, so the colour comes from the
                          vertex and the sheet only shapes it - one sheet serves both
                          themes, hover, selection and disabled states. */
};

/* texture sampling modes used by the fragment shader */
enum ng_texmode { NG_T_SOLID = 0, NG_T_COVERAGE = 1, NG_T_RGBA = 2 };

typedef struct ng_vertex {
    float x, y;            /* logical pixels, origin top-left, y down */
    float u, v;            /* texture coords                          */
    unsigned char r, g, b, a;
} ng_vertex;            /* 20 bytes */

/* An offscreen render target. Backend-neutral: the handles are opaque backend
   tokens (a GL name pair today), and no caller outside a backend inspects them. */
typedef struct ng_fbo {
    ng_tex fbo, tex;
    int w, h;
} ng_fbo;

#define NG_OUTLINE_MAX 4096      /* rects the seam holds for one frame */

typedef struct ng_gpu {
    void* be;                  /* backend context (ng_gpu_be_gl in the GL build) */
    int pxW, pxH;          /* current render target size in pixels */
    float scale;           /* logical px -> pixel scale (DPI)      */
    int clipX, clipY, clipW, clipH;   /* current clip in logical px */
    int clipValid;
    int clipStk[NG_CLIP_STACK][4];  /* saved clips (nested widgets) */
    int clipSp;
    ng_vertex* verts;
    int nverts, maxQuads;
    int curTex, curMode, curBlend;
    int shaderBound;       /* which program is currently active (0 none, 1 main, 2 round) */
    /* small registry of texture sizes (we only ever have a handful of textures:
       the 2 glyph atlases, the sprite sheets and the offscreen FBOs) */
    struct { unsigned int tex; int w, h; } texReg[32];
    int nTexReg;
    int curTexW, curTexH;
    int err;
    /* frame counters, for the headless "prof" command: the number of quads,
       DrawArrays calls, state changes that broke a batch, scissor updates and
       rounded-rect draws in the last frame(s). */
    int cQuad, cFlush, cStateBreak, cScissor, cRound;
    /* The frost snapshot: a screen-sized copy of the render target
       taken the moment a popup surface starts drawing, so the popup's fill -
       frosted glass - can show the scene behind it blurred (the round shader's
       uFrost path). Created on the first popup at the target's resolution and
       retired by a resize only when the next frost surface needs it - it is
       then recreated at the new resolution and snapshotted on that frame, one
       snapshot per size change rather than one per resize event; freed with the
       renderer. The snapshot excludes the popup that triggers it (its shadow and
       fill land on the target afterwards) and includes every popup drawn before
       it in the frame, which is what actually sits behind the surface. */
    ng_fbo frost;
    /* The frost cache (perf): drawHash is a rolling FNV-1a hash of everything
       that reaches the target since the last clear - the clear colour, batch
       state changes, clip changes, the batched vertex bytes at every flush and
       the round draws' own inputs. snapHash is the hash at the last frost
       snapshot; when the two match (and the texture is the target's size), the
       target's content at the snapshot point is the same picture the frost
       texture already holds, and the snapshot is skipped - the whole blit +
       ReadPixels + CPU blur + upload chain, which at 1280x800 cost more than
       the rest of the frame put together. Hovering a popup therefore costs no
       snapshot at all: the scene behind it does not change, so its picture
       does not either. The hash is a pure function of the draw stream, so the
       screenshot harness stays deterministic. */
    unsigned long long drawHash, snapHash;
    int snapValid, snapW, snapH;
    /* The sampling rect the cached snapshot's blurred bytes cover, in snapshot
       pixels (image order): the cache may only skip the snapshot when the
       popup about to draw samples inside it - outside the rect the texture
       holds whatever an older snapshot left, and a rect that reaches past it
       pays for a fresh one. */
    int snapRX, snapRY, snapRW, snapRH;
    /* Shift+F6: draw a 1 px red line just inside every quad. Two same-coloured
       rectangles read as one shape, so the only way to see the seams is to draw them.
       Off unless asked for, and the lines are not counted as quads: the overlay reports
       what the interface cost, and a debug aid inflating its own measurement would make
       the printed number worth nothing. */
    int outline;
    /* The rects the seam was asked for during this frame, drawn together when the
       frame is over - see ng_gpu_draw_outlines. Four floats per rect. */
    float outl[NG_OUTLINE_MAX * 4];
    int   nOutl;
    int cOutline;                    /* seam rects collected; not one of the HUD's five */
} ng_gpu;

/* ------------------------------------------------------------------ api ---- */
/* be is the platform's loaded-entry-point table for the selected backend
   (const ng_gl* in the GL build); the core holds it opaquely. */
int  ng_gpu_init(ng_gpu* g, const void* be);
void ng_gpu_free(ng_gpu* g);
void ng_gpu_set_target(ng_gpu* g, ng_tex fbo, int pxW, int pxH, float scale);
void ng_gpu_clear(ng_gpu* g, ng_color c);
void ng_gpu_set_clip(ng_gpu* g, int x, int y, int w, int h);   /* absolute clip */
void ng_gpu_clip_intersect(ng_gpu* g, int x, int y, int w, int h);
void ng_gpu_reset_clip(ng_gpu* g);
/* a widget that clips its children must restore the PARENT's clip, not clear
   it: push before intersecting, pop afterwards */
void ng_gpu_clip_push(ng_gpu* g);
void ng_gpu_clip_pop(ng_gpu* g);
void ng_gpu_flush(ng_gpu* g);

void ng_gpu_rect(ng_gpu* g, float x, float y, float w, float h, ng_color c);
void ng_gpu_rect_grad(ng_gpu* g, float x, float y, float w, float h, ng_color top, ng_color bot);
void ng_gpu_tex(ng_gpu* g, ng_tex tex, int sx, int sy, int sw, int sh,
                  float dx, float dy, float dw, float dh, ng_color mod, int texmode, int blend);
/* The rotating chevron (the tree's reveal and the combobox's dropdown arrow):
   the caller turns the cell's square about its own centre on the CPU and hands
   the centre, the half-extents and the turn's (cos, sin) - this emits the two
   triangles with the texture corners riding the geometry corners, so the glyph
   turns with the ramp it belongs to. The rotation happens before a vertex
   reaches a backend: the GL and DX11 builds rasterize the same vertices, the
   twin identity holds without a shader transform and without a second
   per-backend path. At (1, 0) the quad is byte-identical to ng_gpu_tex's. */
void ng_gpu_tex_rot(ng_gpu* g, ng_tex tex, int sx, int sy, int sw, int sh,
                    float cx, float cy, float hw, float hh,
                    float ca, float sa, ng_color mod, int texmode, int blend);
void ng_gpu_stats_reset(ng_gpu* g);
/* the seam overlay: draw the rects collected while the frame was drawn */
void ng_gpu_draw_outlines(ng_gpu* g);
void ng_gpu_round(ng_gpu* g, float x, float y, float w, float h, float radius,
                    ng_color fillTop, ng_color fillBot, ng_color border, float borderW);
/* the frost variant: the same rounded rect, but the fill is the popup glass -
   the CPU-blurred scene snapshot (ng_gpu_frost_scene) sampled through the
   fill, lifted toward the milky scatter white, and the border ring drawn as a
   solid contour at its full alpha. Popup surfaces only (ui_skin_popup and the
   view model's popup paint); every other rounded rect stays plain. */
void ng_gpu_round_frost(ng_gpu* g, float x, float y, float w, float h, float radius,
                        ng_color fillTop, ng_color fillBot, ng_color border, float borderW);
/* Snapshot the current target into the frost texture (created/resized as
   needed), so the next frost rounded-rect draw samples the scene as it
   stands. Called by the popup surfaces (ui_skin_popup, the view model's
   popup paint) right before their shadow: the snapshot is the scene behind
   the popup, and the fill drawn after it shows that scene blurred. The rect
   (logical px) is the popup surface's own footprint - the surface the fill
   below will frost - and it aligns the CPU diffusion to the sampling area:
   the snapshot texture stays the full window (the source of truth), but only
   the rect's blurred bytes are computed and uploaded, because the fill's one
   texelFetch per fragment only ever reads inside it. The snapshot is cached
   against the scene hash below - a frame whose draws since the last snapshot
   are byte-identical reuses the texture instead of paying for the blit,
   readback, CPU blur and upload again. */
void ng_gpu_frost_scene(ng_gpu* g, float x, float y, float w, float h);

ng_tex   ng_gpu_upload(ng_gpu* g, int w, int h, const unsigned char* data, int channels);
void       ng_gpu_update(ng_gpu* g, ng_tex tex, int w, int h, const unsigned char* data, int channels);
void       ng_gpu_drop(ng_gpu* g, ng_tex tex);

int  ng_fbo_create(ng_gpu* g, ng_fbo* f, int w, int h);
void ng_fbo_free(ng_gpu* g, ng_fbo* f);
/* reads the current target into RGBA bytes, top-down (image) row order */
void ng_gpu_readback(ng_gpu* g, int w, int h, unsigned char* out);

/* the backend's own name for its renderer (GL_RENDERER in the GL build), for
   the startup log - no caller outside a backend asks which API is underneath */
const char* ng_gpu_backend_name(ng_gpu* g);
/* make sure queued work has landed; the screenshot path needs it before readback */
void ng_gpu_finish(ng_gpu* g);

#ifdef SQLO_GPU_D3D11
/* Host hooks, D3D11 build only. The swapchain belongs to the window, so the
   host layer attaches it once the window exists, presents the finished frame
   after each frame's draws, and asks whether the device was lost (TDR or a
   driver reset) - the refuse-don't-crash policy: one message, then exit.
   In the GL build these do not exist; the host calls RGFW's swap instead. */
void ng_gpu_dx11_set_swapchain(ng_gpu* g, void* hwnd, int pxW, int pxH);
void ng_gpu_dx11_present(ng_gpu* g);
int  ng_gpu_dx11_removed(ng_gpu* g);
#endif

#endif /* NG_GPU_H */

/* ------------------------------------------------------------ implementation - */
#ifdef NG_GPU_IMPL
#ifndef NG_GPU_IMPL_DONE
#define NG_GPU_IMPL_DONE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ----------------------------------------------------- frost CPU blur ------ */
/* The frost diffusion lives on the CPU, not in the shader. The
   VM's WARP driver collapses any round FS that reads the frost SRV more than
   once - the multi-read variants render blur~0 while a single read at the
   same coordinates returns scene content - so the snapshot is box-blurred
   HERE, in identical C on both backends, on the CPU-side pixel buffer before
   the texture is written, and the round shader is reduced to ONE read of the
   pre-blurred texture. Separable box blur, radius NG_FROST_RADIUS texels per
   axis (5 taps a side: the 25-tap span of the old in-shader grid, but
   contiguous, which reads as diffuse scatter rather than a sparse pattern);
   pure integer arithmetic - deterministic, and the two backends land on the
   same bytes by construction because they run this same function - with the
   sample coordinates clamped at the snapshot edge (edge replicate). Each axis
   runs as a sliding window: the window sum for x is the sum for x-1 plus the
   tap entering at the right edge minus the tap leaving at the left (clamped,
   so edge replication falls out for free) - O(1) per pixel instead of the 5
   taps, which matters because a snapshot that misses the cache pays this for
   every pixel of the target. The division is the one the naive tap sum ran,
   so the output bytes are the naive sum's bytes. px holds the w*h*4 RGBA
   buffer the blur runs on (the blurred snapshot ends up back in it); tmp is
   the horizontal pass's scratch, the same size. Both buffers belong to the
   backend that snapshots (allocated with the frost texture, freed with it),
   so the snapshot path never allocates. */
#define NG_FROST_RADIUS 2
_Static_assert(NG_FROST_RADIUS == 2,
               "ng_frost_cpu_blur's magic /5 is exact only for radius 2");
/* (s * 52429) >> 18 == s / 5 for every s in [0, 1275] - verified
   exhaustively; a window sum is at most 5 taps * 255. gcc's -Os emits a
   hardware div for the literal /5, so the magic is spelled out. */
#define NG_FROST_DIV5(s) ((unsigned char)(((s) * 52429u) >> 18))
static void ng_frost_cpu_blur(unsigned char* px, unsigned char* tmp, int w, int h) {
    const int R = NG_FROST_RADIUS;
    const size_t rs = (size_t)w * 4;
    int x, y;
    /* horizontal pass: px -> tmp */
    for (y = 0; y < h; y++) {
        const unsigned char* row = px + (size_t)y * rs;
        unsigned char* out = tmp + (size_t)y * rs;
        const unsigned char* r1 = row + (size_t)(1 < w ? 4 : 4 * (w - 1));
        const unsigned char* r2 = row + (size_t)(2 < w ? 8 : 4 * (w - 1));
        unsigned s0 = 3 * row[0] + r1[0] + r2[0];
        unsigned s1 = 3 * row[1] + r1[1] + r2[1];
        unsigned s2 = 3 * row[2] + r1[2] + r2[2];
        unsigned s3 = 3 * row[3] + r1[3] + r2[3];
        /* head: x = 0 .. min(R, w-1): aout = clamp(x-R) = 0, ain clamped */
        int hend = R < w - 1 ? R : w - 1;
        for (x = 0; x <= hend; x++) {
            out[0] = NG_FROST_DIV5(s0); out[1] = NG_FROST_DIV5(s1);
            out[2] = NG_FROST_DIV5(s2); out[3] = NG_FROST_DIV5(s3);
            out += 4;
            if (x + 1 < w) {
                int ain = x + R + 1; if (ain >= w) ain = w - 1;
                const unsigned char* p = row + (size_t)ain * 4;
                s0 += p[0] - row[0]; s1 += p[1] - row[1];
                s2 += p[2] - row[2]; s3 += p[3] - row[3];
            }
        }
        /* middle: x = R+1 .. w-2-R: both taps unclamped, pointer-walked */
        int mlo = R + 1, mhi = w - 2 - R;   /* inclusive; empty when mhi < mlo */
        if (mhi >= mlo) {
            const unsigned char* ain_p = row + (size_t)(mlo + R + 1) * 4;
            const unsigned char* aout_p = row + (size_t)(mlo - R) * 4;
            for (x = mlo; x <= mhi; x++) {
                out[0] = NG_FROST_DIV5(s0); out[1] = NG_FROST_DIV5(s1);
                out[2] = NG_FROST_DIV5(s2); out[3] = NG_FROST_DIV5(s3);
                out += 4;
                s0 += ain_p[0] - aout_p[0]; s1 += ain_p[1] - aout_p[1];
                s2 += ain_p[2] - aout_p[2]; s3 += ain_p[3] - aout_p[3];
                ain_p += 4; aout_p += 4;
            }
        }
        /* tail: x = max(R+1, w-1-R) .. w-1: ain clamped to w-1 */
        int tlo = w - 1 - R; if (tlo < R + 1) tlo = R + 1;
        for (x = tlo; x < w; x++) {
            out[0] = NG_FROST_DIV5(s0); out[1] = NG_FROST_DIV5(s1);
            out[2] = NG_FROST_DIV5(s2); out[3] = NG_FROST_DIV5(s3);
            out += 4;
            if (x + 1 < w) {
                int ain = x + R + 1; if (ain >= w) ain = w - 1;
                int aout = x - R; if (aout < 0) aout = 0;
                const unsigned char* pi = row + (size_t)ain * 4;
                const unsigned char* po = row + (size_t)aout * 4;
                s0 += pi[0] - po[0]; s1 += pi[1] - po[1];
                s2 += pi[2] - po[2]; s3 += pi[3] - po[3];
            }
        }
    }
    /* vertical pass: tmp -> px, blocked four columns at a time: a column at
       a time strides w*4 bytes per row and re-touches the same cache lines
       once per column, while a four-column block walks one 16-byte chunk per
       row - a single stream - with the window-slide loads and the 16 output
       bytes shared across the block. The last w % 4 columns run one at a
       time below. */
    const size_t vs = rs;
    int xb = 0;
    for (; xb + 4 <= w; xb += 4) {
        unsigned S0[4], S1[4], S2[4], S3[4];
        const unsigned char* col = tmp + (size_t)xb * 4;
        const unsigned char* c1 = col + (size_t)(1 < h ? vs : vs * (h - 1));
        const unsigned char* c2 = col + (size_t)(2 < h ? 2 : h - 1) * vs;
        for (int b = 0; b < 4; b++) {
            S0[b] = 3 * col[b*4+0] + c1[b*4+0] + c2[b*4+0];
            S1[b] = 3 * col[b*4+1] + c1[b*4+1] + c2[b*4+1];
            S2[b] = 3 * col[b*4+2] + c1[b*4+2] + c2[b*4+2];
            S3[b] = 3 * col[b*4+3] + c1[b*4+3] + c2[b*4+3];
        }
        unsigned char* dst = px + (size_t)xb * 4;
        int vend = R < h - 1 ? R : h - 1;
        for (int y = 0; y <= vend; y++) {
            dst[0] = NG_FROST_DIV5(S0[0]); dst[1] = NG_FROST_DIV5(S1[0]); dst[2] = NG_FROST_DIV5(S2[0]); dst[3] = NG_FROST_DIV5(S3[0]);
            dst[4] = NG_FROST_DIV5(S0[1]); dst[5] = NG_FROST_DIV5(S1[1]); dst[6] = NG_FROST_DIV5(S2[1]); dst[7] = NG_FROST_DIV5(S3[1]);
            dst[8] = NG_FROST_DIV5(S0[2]); dst[9] = NG_FROST_DIV5(S1[2]); dst[10] = NG_FROST_DIV5(S2[2]); dst[11] = NG_FROST_DIV5(S3[2]);
            dst[12] = NG_FROST_DIV5(S0[3]); dst[13] = NG_FROST_DIV5(S1[3]); dst[14] = NG_FROST_DIV5(S2[3]); dst[15] = NG_FROST_DIV5(S3[3]);
            dst += vs;
            if (y + 1 < h) {
                int ain = y + R + 1; if (ain >= h) ain = h - 1;
                const unsigned char* p = col + (size_t)ain * vs;
                S0[0] += p[0] - col[0];   S1[0] += p[1] - col[1];
                S2[0] += p[2] - col[2];   S3[0] += p[3] - col[3];
                S0[1] += p[4] - col[4];   S1[1] += p[5] - col[5];
                S2[1] += p[6] - col[6];   S3[1] += p[7] - col[7];
                S0[2] += p[8] - col[8];   S1[2] += p[9] - col[9];
                S2[2] += p[10] - col[10]; S3[2] += p[11] - col[11];
                S0[3] += p[12] - col[12]; S1[3] += p[13] - col[13];
                S2[3] += p[14] - col[14]; S3[3] += p[15] - col[15];
            }
        }
        int mlo = R + 1, mhi = h - 2 - R;
        if (mhi >= mlo) {
            const unsigned char* ain_p = col + (size_t)(mlo + R + 1) * vs;
            const unsigned char* aout_p = col + (size_t)(mlo - R) * vs;
            for (int y = mlo; y <= mhi; y++) {
                dst[0] = NG_FROST_DIV5(S0[0]); dst[1] = NG_FROST_DIV5(S1[0]); dst[2] = NG_FROST_DIV5(S2[0]); dst[3] = NG_FROST_DIV5(S3[0]);
                dst[4] = NG_FROST_DIV5(S0[1]); dst[5] = NG_FROST_DIV5(S1[1]); dst[6] = NG_FROST_DIV5(S2[1]); dst[7] = NG_FROST_DIV5(S3[1]);
                dst[8] = NG_FROST_DIV5(S0[2]); dst[9] = NG_FROST_DIV5(S1[2]); dst[10] = NG_FROST_DIV5(S2[2]); dst[11] = NG_FROST_DIV5(S3[2]);
                dst[12] = NG_FROST_DIV5(S0[3]); dst[13] = NG_FROST_DIV5(S1[3]); dst[14] = NG_FROST_DIV5(S2[3]); dst[15] = NG_FROST_DIV5(S3[3]);
                dst += vs;
                S0[0] += ain_p[0] - aout_p[0];   S1[0] += ain_p[1] - aout_p[1];
                S2[0] += ain_p[2] - aout_p[2];   S3[0] += ain_p[3] - aout_p[3];
                S0[1] += ain_p[4] - aout_p[4];   S1[1] += ain_p[5] - aout_p[5];
                S2[1] += ain_p[6] - aout_p[6];   S3[1] += ain_p[7] - aout_p[7];
                S0[2] += ain_p[8] - aout_p[8];   S1[2] += ain_p[9] - aout_p[9];
                S2[2] += ain_p[10] - aout_p[10]; S3[2] += ain_p[11] - aout_p[11];
                S0[3] += ain_p[12] - aout_p[12]; S1[3] += ain_p[13] - aout_p[13];
                S2[3] += ain_p[14] - aout_p[14]; S3[3] += ain_p[15] - aout_p[15];
                ain_p += vs; aout_p += vs;
            }
        }
        int tlo = h - 1 - R; if (tlo < R + 1) tlo = R + 1;
        for (int y = tlo; y < h; y++) {
            dst[0] = NG_FROST_DIV5(S0[0]); dst[1] = NG_FROST_DIV5(S1[0]); dst[2] = NG_FROST_DIV5(S2[0]); dst[3] = NG_FROST_DIV5(S3[0]);
            dst[4] = NG_FROST_DIV5(S0[1]); dst[5] = NG_FROST_DIV5(S1[1]); dst[6] = NG_FROST_DIV5(S2[1]); dst[7] = NG_FROST_DIV5(S3[1]);
            dst[8] = NG_FROST_DIV5(S0[2]); dst[9] = NG_FROST_DIV5(S1[2]); dst[10] = NG_FROST_DIV5(S2[2]); dst[11] = NG_FROST_DIV5(S3[2]);
            dst[12] = NG_FROST_DIV5(S0[3]); dst[13] = NG_FROST_DIV5(S1[3]); dst[14] = NG_FROST_DIV5(S2[3]); dst[15] = NG_FROST_DIV5(S3[3]);
            dst += vs;
            if (y + 1 < h) {
                int ain = y + R + 1; if (ain >= h) ain = h - 1;
                int aout = y - R; if (aout < 0) aout = 0;
                const unsigned char* pi = col + (size_t)ain * vs;
                const unsigned char* po = col + (size_t)aout * vs;
                S0[0] += pi[0] - po[0];   S1[0] += pi[1] - po[1];
                S2[0] += pi[2] - po[2];   S3[0] += pi[3] - po[3];
                S0[1] += pi[4] - po[4];   S1[1] += pi[5] - po[5];
                S2[1] += pi[6] - po[6];   S3[1] += pi[7] - po[7];
                S0[2] += pi[8] - po[8];   S1[2] += pi[9] - po[9];
                S2[2] += pi[10] - po[10]; S3[2] += pi[11] - po[11];
                S0[3] += pi[12] - po[12]; S1[3] += pi[13] - po[13];
                S2[3] += pi[14] - po[14]; S3[3] += pi[15] - po[15];
            }
        }
    }
    /* the last w % 4 columns, one at a time */
    for (; xb < w; xb++) {
        const unsigned char* col = tmp + (size_t)xb * 4;
        const unsigned char* c1 = col + (size_t)(1 < h ? vs : vs * (h - 1));
        const unsigned char* c2 = col + (size_t)(2 < h ? 2 : h - 1) * vs;
        unsigned s0 = 3 * col[0] + c1[0] + c2[0];
        unsigned s1 = 3 * col[1] + c1[1] + c2[1];
        unsigned s2 = 3 * col[2] + c1[2] + c2[2];
        unsigned s3 = 3 * col[3] + c1[3] + c2[3];
        unsigned char* dst = px + (size_t)xb * 4;
        int vend = R < h - 1 ? R : h - 1;
        for (int y = 0; y <= vend; y++) {
            dst[0] = NG_FROST_DIV5(s0); dst[1] = NG_FROST_DIV5(s1);
            dst[2] = NG_FROST_DIV5(s2); dst[3] = NG_FROST_DIV5(s3);
            dst += vs;
            if (y + 1 < h) {
                int ain = y + R + 1; if (ain >= h) ain = h - 1;
                const unsigned char* p = col + (size_t)ain * vs;
                s0 += p[0] - col[0]; s1 += p[1] - col[1];
                s2 += p[2] - col[2]; s3 += p[3] - col[3];
            }
        }
        int mlo = R + 1, mhi = h - 2 - R;
        if (mhi >= mlo) {
            const unsigned char* ain_p = col + (size_t)(mlo + R + 1) * vs;
            const unsigned char* aout_p = col + (size_t)(mlo - R) * vs;
            for (int y = mlo; y <= mhi; y++) {
                dst[0] = NG_FROST_DIV5(s0); dst[1] = NG_FROST_DIV5(s1);
                dst[2] = NG_FROST_DIV5(s2); dst[3] = NG_FROST_DIV5(s3);
                dst += vs;
                s0 += ain_p[0] - aout_p[0]; s1 += ain_p[1] - aout_p[1];
                s2 += ain_p[2] - aout_p[2]; s3 += ain_p[3] - aout_p[3];
                ain_p += vs; aout_p += vs;
            }
        }
        int tlo = h - 1 - R; if (tlo < R + 1) tlo = R + 1;
        for (int y = tlo; y < h; y++) {
            dst[0] = NG_FROST_DIV5(s0); dst[1] = NG_FROST_DIV5(s1);
            dst[2] = NG_FROST_DIV5(s2); dst[3] = NG_FROST_DIV5(s3);
            dst += vs;
            if (y + 1 < h) {
                int ain = y + R + 1; if (ain >= h) ain = h - 1;
                int aout = y - R; if (aout < 0) aout = 0;
                const unsigned char* pi = col + (size_t)ain * vs;
                const unsigned char* po = col + (size_t)aout * vs;
                s0 += pi[0] - po[0]; s1 += pi[1] - po[1];
                s2 += pi[2] - po[2]; s3 += pi[3] - po[3];
            }
        }
    }
}
#undef NG_FROST_DIV5

/* The snapshot's diffusion, aligned to a sampling rect. The blurred bytes are
   only ever sampled inside the popup quad's footprint - the round fill does
   ONE texelFetch of the fragment's own pixel - so only that rect needs
   computing and uploading; the rest of the snapshot texture keeps whatever it
   already held, unsampled. The rect's bytes are the full-window blur's bytes,
   term for term: the blur reads its source from the FULL snapshot buffer with
   the kernel's radius of margin around the rect (the padded rect below), so
   every window tap a rect pixel needs is a true scene pixel, and the
   edge-replicate clamps still fall on the snapshot's own edges exactly where
   the full blur's would. A tap of a rect pixel never reaches past the padded
   rect, and the padded rect's own edge pixels - blurred with windows the full
   blur would have widened - are never read by a rect pixel, so their narrower
   windows cannot leak in. The padded source rect is copied compact into tmp,
   blurred in place there (px is the scratch - the copy is complete and the
   source rows it overwrites are no longer wanted), and the rect's own rows are
   copied back to the front of px, contiguous, ready for the backend's sub-rect
   upload. A rect that clamps to nothing blurs the whole snapshot, as the
   full-window path always did. Both buffers belong to the backend that
   snapshots (allocated with the frost texture): tmp is at least srcW*srcH*4,
   so the compact copy always fits. */
static void ng_frost_blur_rect(unsigned char* px, unsigned char* tmp,
                               int srcW, int srcH, int rx, int ry, int rw, int rh) {
    const int R = NG_FROST_RADIUS;
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx + rw > srcW) rw = srcW - rx;
    if (ry + rh > srcH) rh = srcH - ry;
    if (rw < 1 || rh < 1) {           /* nothing to sample: the whole snapshot */
        ng_frost_cpu_blur(px, tmp, srcW, srcH);
        return;
    }
    /* the source side: the rect with the kernel's reach around it, clamped to
       the snapshot - the full blur's window for a rect pixel, clipped where the
       snapshot itself ends (its edge replicate does the clipping there) */
    int x0 = rx - R; if (x0 < 0) x0 = 0;
    int y0 = ry - R; if (y0 < 0) y0 = 0;
    int x1 = rx + rw + R; if (x1 > srcW) x1 = srcW;
    int y1 = ry + rh + R; if (y1 > srcH) y1 = srcH;
    int pw = x1 - x0, ph = y1 - y0;
    for (int j = 0; j < ph; j++)
        memcpy(tmp + (size_t)j * (size_t)pw * 4,
               px + ((size_t)(y0 + j) * (size_t)srcW + (size_t)x0) * 4,
               (size_t)pw * 4);
    ng_frost_cpu_blur(tmp, px, pw, ph);
    for (int j = 0; j < rh; j++)
        memcpy(px + (size_t)j * (size_t)rw * 4,
               tmp + ((size_t)(ry - y0 + j) * (size_t)pw + (size_t)(rx - x0)) * 4,
               (size_t)rw * 4);
}

/* ------------------------------------------------------- backend seam ------ */
/* Exactly one backend defines the ng_gpu_be_* primitives the core below calls.
   SQLO_GPU_D3D11 selects the Direct3D 11 backend (Windows); everything else
   gets OpenGL, which is also the headless/EGL build's backend by design. */
#if defined(SQLO_GPU_D3D11)
#include "ng_gpu_be_dx11.h"
#else
#include "ng_gpu_be_gl.h"
#endif

/* ------------------------------------------------------------ scene hash ---
   The frost cache's picture of the frame: a rolling FNV-1a hash over every
   input that can change a pixel of the target - the clear colour, batch state
   changes, clip changes, the batched vertex bytes (hashed once per flush, so
   every vertex is counted exactly once) and the round draws' own inputs. The
   hash restarts at each clear, so it covers the draws from the frame's start;
   ng_gpu_frost_scene compares it against the hash at the last snapshot to
   decide whether the scene behind a popup is the picture the frost texture
   already holds. A few tens of multiplies per draw - nothing next to the
   snapshot it can skip - and a pure function of the draw stream, so the same
   script draws the same hashes on every run. */
#define NG_FNV_SEED  1469598103934665603ULL
#define NG_FNV_PRIME 1099511628211ULL
static void gpu_hash(ng_gpu* g, unsigned long long v) {
    g->drawHash = (g->drawHash ^ v) * NG_FNV_PRIME;
}
static unsigned long long gpu_hash_f(float f) {
    unsigned int u; memcpy(&u, &f, 4); return u;
}

/* ---------------------------------------------------------------- clipping -- */
/* The pixel conversion and the bottom-origin y flip belong to the backend; the
   core only knows the clip in logical pixels and whether it is on. */
static void gpu_apply_clip(ng_gpu* g) {
    if (!g->clipValid) {
        ng_gpu_be_scissor(g, 0, 0, 0, 0, 0);
        return;
    }
    g->cScissor++;
    ng_gpu_be_scissor(g, g->clipX, g->clipY, g->clipW, g->clipH, 1);
}

void ng_gpu_set_clip(ng_gpu* g, int x, int y, int w, int h) {
    ng_gpu_flush(g);
    g->clipX = x; g->clipY = y; g->clipW = w; g->clipH = h;
    g->clipValid = (w > 0 && h > 0);
    gpu_apply_clip(g);
    /* the scene hash: a clip change re-cuts every pixel the frame has drawn */
    gpu_hash(g, (unsigned long long)(unsigned)x * 8191u + (unsigned)y);
    gpu_hash(g, (unsigned long long)(unsigned)w * 8191u + (unsigned)h);
}
void ng_gpu_clip_intersect(ng_gpu* g, int x, int y, int w, int h) {
    int x2 = x + w, y2 = y + h;
    if (g->clipValid) {
        if (g->clipX > x) x = g->clipX;
        if (g->clipY > y) y = g->clipY;
        if (g->clipX + g->clipW < x2) x2 = g->clipX + g->clipW;
        if (g->clipY + g->clipH < y2) y2 = g->clipY + g->clipH;
    }
    ng_gpu_set_clip(g, x, y, x2 - x, y2 - y);
}
void ng_gpu_reset_clip(ng_gpu* g) { ng_gpu_set_clip(g, 0, 0, 1 << 20, 1 << 20); g->clipValid = 0; gpu_apply_clip(g); }
void ng_gpu_clip_push(ng_gpu* g) {
    if (g->clipSp >= NG_CLIP_STACK) return;
    g->clipStk[g->clipSp][0] = g->clipX; g->clipStk[g->clipSp][1] = g->clipY;
    g->clipStk[g->clipSp][2] = g->clipW; g->clipStk[g->clipSp][3] = g->clipH;
    g->clipSp++;
}
void ng_gpu_clip_pop(ng_gpu* g) {
    if (g->clipSp <= 0) { ng_gpu_reset_clip(g); return; }
    g->clipSp--;
    ng_gpu_set_clip(g, g->clipStk[g->clipSp][0], g->clipStk[g->clipSp][1],
                         g->clipStk[g->clipSp][2], g->clipStk[g->clipSp][3]);
}

/* ---------------------------------------------------------------- batching -- */
void ng_gpu_flush(ng_gpu* g) {
    if (!g->nverts) return;
    g->cFlush++;
    if (g->shaderBound != 1) {
        ng_gpu_be_main_uniforms(g, g->pxW, g->pxH, g->scale);
        g->shaderBound = 1;
    }
    ng_gpu_be_draw(g, g->verts, g->nverts,
                   g->curTex ? (ng_tex)g->curTex : 0, g->curMode, g->curBlend);
    /* the batch's vertex bytes are the picture's shape: hash them once, here,
       where the batch is known complete (the state that shaped them was
       hashed when it changed, and the texture rides in curTex). */
    {
        const unsigned char* p = (const unsigned char*)g->verts;
        int i, nv = g->nverts * (int)sizeof(ng_vertex);
        for (i = 0; i < nv; i += 4) {
            unsigned int u; memcpy(&u, p + i, 4);
            gpu_hash(g, u);
        }
    }
    g->nverts = 0;
}

static void gpu_reg_tex(ng_gpu* g, unsigned int tex, int w, int h) {
    for (int i = 0; i < g->nTexReg; i++)
        if (g->texReg[i].tex == tex) { g->texReg[i].w = w; g->texReg[i].h = h; return; }
    if (g->nTexReg < (int)(sizeof(g->texReg) / sizeof(g->texReg[0]))) {
        g->texReg[g->nTexReg++] = (__typeof__(g->texReg[0])){tex, w, h};
    }
}

static void gpu_state(ng_gpu* g, int tex, int mode, int blend) {
    if (tex != g->curTex) {
        int w = 0, h = 0;
        for (int i = 0; i < g->nTexReg; i++)
            if (g->texReg[i].tex == (unsigned)tex) { w = g->texReg[i].w; h = g->texReg[i].h; break; }
        if (w != g->curTexW || h != g->curTexH) ng_gpu_flush(g);
        g->curTexW = w; g->curTexH = h;
    }
    if (tex != g->curTex || mode != g->curMode || blend != g->curBlend) {
        if (g->nverts) g->cStateBreak++;   /* each break costs one more DrawArrays */
        ng_gpu_flush(g);
        /* the scene hash: after the flush, so the state change lands in the
           stream in the order it happened - the picture it shapes comes next */
        gpu_hash(g, (unsigned long long)(tex * 31 + mode) * 131u + (unsigned)blend);
    }
    g->curTex = tex; g->curMode = mode; g->curBlend = blend;
}

static ng_vertex* gpu_reserve(ng_gpu* g, int n) {
    if (g->nverts + n > g->maxQuads * 6) ng_gpu_flush(g);
    return g->verts + g->nverts;
}

/* Two triangles over a rectangle, in whatever state the batch is already in. The quad
   the interface asked for and the seam drawn around it are both this, so neither can
   differ from the other in how it reaches the GPU. */
static void gpu_emit(ng_gpu* g, float x0, float y0, float x1, float y1,
                     float u0, float v0, float u1, float v1, ng_color c) {
    ng_vertex* v = gpu_reserve(g, 6);
    v[0] = (ng_vertex){x0, y0, u0, v0, c.r, c.g, c.b, c.a};
    v[1] = (ng_vertex){x1, y0, u1, v0, c.r, c.g, c.b, c.a};
    v[2] = (ng_vertex){x1, y1, u1, v1, c.r, c.g, c.b, c.a};
    v[3] = (ng_vertex){x0, y0, u0, v0, c.r, c.g, c.b, c.a};
    v[4] = (ng_vertex){x1, y1, u1, v1, c.r, c.g, c.b, c.a};
    v[5] = (ng_vertex){x0, y1, u0, v1, c.r, c.g, c.b, c.a};
    g->nverts += 6;
}

/* The red seam. Four 1 px strips just inside the quad's edge: inside rather than on it,
   because a line on the boundary lands on the neighbour's pixels too and two adjacent
   quads then share one line instead of getting two - the opposite of what this is for.
   Emitted straight into the current batch (cannot break one), no cQuad (cannot change
   the overlay's counters). */
static void gpu_outline(ng_gpu* g, float x0, float y0, float x1, float y1) {
    if (x1 - x0 < 2 || y1 - y0 < 2) return;      /* nothing to draw a seam on */
    if (g->nOutl >= NG_OUTLINE_MAX) return;    /* the list is full; the rest go unseen */
    float* r = &g->outl[g->nOutl * 4];
    r[0] = x0; r[1] = y0; r[2] = x1; r[3] = y1;
    g->nOutl++;
    g->cOutline++;
}

static void gpu_quad(ng_gpu* g, float x0, float y0, float x1, float y1,
                     float u0, float v0, float u1, float v1, ng_color c) {
    gpu_emit(g, x0, y0, x1, y1, u0, v0, u1, v1, c);
    g->cQuad++;
    if (g->outline) gpu_outline(g, x0, y0, x1, y1);
}

/* ----------------------------------------------------------- lifecycle ----- */
int ng_gpu_init(ng_gpu* g, const void* be) {
    memset(g, 0, sizeof(*g));
    g->scale = 1.0f;
    g->maxQuads = NG_MAX_QUADS;
    g->verts = (ng_vertex*)malloc(sizeof(ng_vertex) * (size_t)g->maxQuads * 6);
    if (!g->verts) return 1;
    return ng_gpu_be_init(g, be);
}

void ng_gpu_free(ng_gpu* g) {
    if (!g->be) return;
    ng_fbo_free(g, &g->frost);   /* the backend is still there to free it */
    ng_gpu_be_free(g);
    free(g->verts);
    g->verts = NULL;
}

const char* ng_gpu_backend_name(ng_gpu* g) { return ng_gpu_be_name(g); }
void ng_gpu_finish(ng_gpu* g) { ng_gpu_be_finish(g); }

void ng_gpu_frost_scene(ng_gpu* g, float x, float y, float w, float h);

void ng_gpu_set_target(ng_gpu* g, ng_tex fbo, int pxW, int pxH, float scale) {
    ng_gpu_flush(g);
    ng_gpu_be_set_target(g, fbo, pxW, pxH);
    g->pxW = pxW; g->pxH = pxH; g->scale = scale > 0 ? scale : 1.0f;
    g->clipValid = 0;
    g->shaderBound = 0;
    /* The frost snapshot lives at the target's resolution. A resize does not
       retire it here: the old-resolution texture stays until the next frost
       surface needs it, and ng_gpu_frost_scene's own size check retires and
       recreates it at the new resolution on that frame - one snapshot, of the
       scene as that frame draws it. Retiring it here instead would snapshot
       the resized target before the frame's draws land - a picture of nothing -
       and leave the frost surface paying for a second snapshot behind it, one
       pair per event of a resize stream rather than one per size change.
       A target that never had a frost texture still gets one here: a snapshot
       texture that is created, written and sampled inside one frame reads back
       empty on some backends (WARP renders the fill over black), so the first
       frame gives it a write up front and the first popup surface then finds a
       texture the backend has already written once. */
    if (!g->frost.fbo && !g->frost.tex && pxW > 0 && pxH > 0)
        ng_gpu_frost_scene(g, 0, 0, (float)pxW / g->scale, (float)pxH / g->scale);
}

/* The frost snapshot: see the api comment above. Creation goes through the
   backend seam (not ng_fbo_create) because an FBO created mid-frame must not
   disturb the frame's clip stack or shader state, and the GL backend's own
   fbo_create binds the new target - the frost seam puts the frame back. */
void ng_gpu_frost_scene(ng_gpu* g, float x, float y, float w, float h) {
    if (g->pxW < 1 || g->pxH < 1) return;
    ng_gpu_flush(g);
    if ((g->frost.fbo || g->frost.tex) && (g->frost.w != g->pxW || g->frost.h != g->pxH))
        ng_fbo_free(g, &g->frost);
    if (!g->frost.fbo && !g->frost.tex) {
        if (ng_gpu_be_frost_create(g, &g->frost, g->pxW, g->pxH)) {
            g->frost.fbo = g->frost.tex = 0;   /* OOM: plain fills until it works */
            return;
        }
        gpu_reg_tex(g, g->frost.tex, g->pxW, g->pxH);
        g->frost.w = g->pxW; g->frost.h = g->pxH;
        g->snapValid = 0;               /* a fresh texture holds no picture yet */
    }
    /* The sampling rect: the popup quad's footprint, in snapshot pixels. The
       round draw rasterizes the SDF quad - the rect plus the core's 1.5 px
       margin (gpu_round_impl's m) - and a fragment samples the snapshot only
       inside it (the fill's single texelFetch; the border band's samples are
       overwritten by the contour), so nothing outside this rect is ever read.
       The rect is floored/ceiled to whole pixels with a pixel of slack, so
       rasterization rounding cannot leave a sampled pixel outside it; the 1.5
       px margin covers the SDF's aa reach (aa/2 = max(s/4, 1/4) px, never past
       1.5*s px for any scale the renderer runs at). Clamped to the snapshot;
       a rect that clamps to nothing (fully off-screen) falls back to the whole
       window, as the full-window path always did. */
    float s = g->scale;
    int rx  = (int)floorf((x - 1.5f) * s) - 1;
    int ry  = (int)floorf((y - 1.5f) * s) - 1;
    int rx1 = (int)ceilf((x + w + 1.5f) * s) + 1;
    int ry1 = (int)ceilf((y + h + 1.5f) * s) + 1;
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx1 > g->pxW) rx1 = g->pxW;
    if (ry1 > g->pxH) ry1 = g->pxH;
    int rw = rx1 - rx, rh = ry1 - ry;
    if (rw < 1 || rh < 1) { rx = 0; ry = 0; rw = g->pxW; rh = g->pxH; }
    /* The cache: if every draw since the last snapshot hashed the same, the
       target holds the same picture it did then, and the frost texture still
       carries it blurred - skip the blit, readback, CPU blur and upload. The
       popup's own draws (and the hover highlight that rides on them) land
       after this point, so they never invalidate the snapshot they sit on.
       The rect must sit inside what the cached snapshot blurred: outside it
       the texture holds an older picture, and a rect that reaches past it is
       a new sampling area that pays for a fresh snapshot. */
    if (g->snapValid && g->snapHash == g->drawHash &&
        g->snapW == g->pxW && g->snapH == g->pxH &&
        rx >= g->snapRX && ry >= g->snapRY &&
        rx + rw <= g->snapRX + g->snapRW && ry + rh <= g->snapRY + g->snapRH)
        return;
    ng_gpu_be_frost_snapshot(g, rx, ry, rw, rh);
    g->snapHash = g->drawHash;
    g->snapW = g->pxW; g->snapH = g->pxH;
    g->snapRX = rx; g->snapRY = ry; g->snapRW = rw; g->snapRH = rh;
    g->snapValid = 1;
}

void ng_gpu_clear(ng_gpu* g, ng_color c) {
    ng_gpu_flush(g);
    /* a frame starts: the scene hash covers only this frame's draws, and the
       clear colour is its first input */
    g->drawHash = NG_FNV_SEED;
    gpu_hash(g, (unsigned long long)c.r | ((unsigned long long)c.g << 8) |
                ((unsigned long long)c.b << 16) | ((unsigned long long)c.a << 24));
    ng_gpu_be_clear(g, c);
    g->shaderBound = 0;
}

/* --------------------------------------------------------------- draws ----- */
void ng_gpu_rect(ng_gpu* g, float x, float y, float w, float h, ng_color c) {
    if (w <= 0 || h <= 0) return;
    gpu_state(g, 0, NG_T_SOLID, c.a == 255 ? NG_BLEND_NONE : NG_BLEND_ALPHA);
    gpu_quad(g, x, y, x + w, y + h, 0, 0, 1, 1, c);
}

void ng_gpu_rect_grad(ng_gpu* g, float x, float y, float w, float h, ng_color top, ng_color bot) {
    if (w <= 0 || h <= 0) return;
    gpu_state(g, 0, NG_T_SOLID, top.a == 255 && bot.a == 255 ? NG_BLEND_NONE : NG_BLEND_ALPHA);
    ng_vertex* v = gpu_reserve(g, 6);
    v[0] = (ng_vertex){x,     y,     0, 0, top.r, top.g, top.b, top.a};
    v[1] = (ng_vertex){x + w, y,     0, 0, top.r, top.g, top.b, top.a};
    v[2] = (ng_vertex){x + w, y + h, 0, 0, bot.r, bot.g, bot.b, bot.a};
    v[3] = (ng_vertex){x,     y,     0, 0, top.r, top.g, top.b, top.a};
    v[4] = (ng_vertex){x + w, y + h, 0, 0, bot.r, bot.g, bot.b, bot.a};
    v[5] = (ng_vertex){x,     y + h, 0, 0, bot.r, bot.g, bot.b, bot.a};
    g->nverts += 6;
    g->cQuad++;
    if (g->outline) gpu_outline(g, x, y, x + w, y + h);
}

void ng_gpu_tex(ng_gpu* g, ng_tex tex, int sx, int sy, int sw, int sh,
                  float dx, float dy, float dw, float dh, ng_color mod, int texmode, int blend) {
    /* a negative dw or dh flips the destination quad - the chevron uses it to
       draw the down glyph pointing up, winding free because both backends
       rasterize with culling off. A zero extent is still nothing to draw. */
    if (sw <= 0 || sh <= 0 || dw == 0 || dh == 0 || !tex) return;
    gpu_state(g, (int)tex, texmode, blend);
    float tw = (float)(g->curTexW > 0 ? g->curTexW : sw);
    float th = (float)(g->curTexH > 0 ? g->curTexH : sh);
    gpu_quad(g, dx, dy, dx + dw, dy + dh,
             ((float)sx + 0.001f) / tw, ((float)sy + 0.001f) / th,
             ((float)(sx + sw) - 0.001f) / tw, ((float)(sy + sh) - 0.001f) / th, mod);
}

void ng_gpu_tex_rot(ng_gpu* g, ng_tex tex, int sx, int sy, int sw, int sh,
                    float cx, float cy, float hw, float hh,
                    float ca, float sa, ng_color mod, int texmode, int blend) {
    /* A zero extent is still nothing to draw, the way ng_gpu_tex says. */
    if (sw <= 0 || sh <= 0 || hw <= 0 || hh <= 0 || !tex) return;
    gpu_state(g, (int)tex, texmode, blend);
    float tw = (float)(g->curTexW > 0 ? g->curTexW : sw);
    float th = (float)(g->curTexH > 0 ? g->curTexH : sh);
    float u0 = ((float)sx + 0.001f) / tw, v0 = ((float)sy + 0.001f) / th;
    float u1 = ((float)(sx + sw) - 0.001f) / tw, v1 = ((float)(sy + sh) - 0.001f) / th;
    /* The cell's four corners, unrotated, about the centre - then turned about
       (cx, cy). Visual clockwise on a y-down screen is (x, y) -> (x*ca - y*sa,
       x*sa + y*ca), so a chevron drawn pointing right turned a quarter turn
       points down, and the sheet's two chevrons are exact quarter turns of one
       another about the cell centre - the turn lands on the neighbour glyph's
       geometry, not near it. */
    float dx[4] = { -hw,  hw,  hw, -hw };
    float dy[4] = { -hh, -hh,  hh,  hh };
    float px[4], py[4];
    for (int i = 0; i < 4; i++) {
        px[i] = cx + dx[i] * ca - dy[i] * sa;
        py[i] = cy + dx[i] * sa + dy[i] * ca;
    }
    /* Two triangles in the axis-aligned emit's corner order - TL TR BR, TL BR
       BL - with each texture corner riding the geometry corner it belongs to,
       so the glyph turns with the quad. Same batch, same state machine, same
       vertex stream as ng_gpu_tex: nothing here is backend's business. */
    ng_vertex* v = gpu_reserve(g, 6);
    v[0] = (ng_vertex){px[0], py[0], u0, v0, mod.r, mod.g, mod.b, mod.a};
    v[1] = (ng_vertex){px[1], py[1], u1, v0, mod.r, mod.g, mod.b, mod.a};
    v[2] = (ng_vertex){px[2], py[2], u1, v1, mod.r, mod.g, mod.b, mod.a};
    v[3] = (ng_vertex){px[0], py[0], u0, v0, mod.r, mod.g, mod.b, mod.a};
    v[4] = (ng_vertex){px[2], py[2], u1, v1, mod.r, mod.g, mod.b, mod.a};
    v[5] = (ng_vertex){px[3], py[3], u0, v1, mod.r, mod.g, mod.b, mod.a};
    g->nverts += 6;
    g->cQuad++;
    /* the seam's box: the rotated corners' extent, the way gpu_quad boxes the
       axis-aligned quad it draws */
    if (g->outline) {
        float x0 = px[0], x1 = px[0], y0 = py[0], y1 = py[0];
        for (int i = 1; i < 4; i++) {
            if (px[i] < x0) x0 = px[i];
            if (px[i] > x1) x1 = px[i];
            if (py[i] < y0) y0 = py[i];
            if (py[i] > y1) y1 = py[i];
        }
        gpu_outline(g, x0, y0, x1, y1);
    }
}

/* The seams, all of them, at the end of the frame.

   Not drawn where each quad was drawn, and that is the whole design: a quad in a glyph
   batch is drawn with the atlas and a multiply, so a red strip emitted inside that
   batch would be a strip of the atlas tinted red - not a line over text, which is
   exactly where a person wants to see the edges. Collected during the frame and drawn
   once, in one solid batch on top of everything, they are one-pixel red over anything,
   and the frame's batches stay untouched, so the overlay's batch counters still
   describe the interface rather than the debug aid. */
void ng_gpu_draw_outlines(ng_gpu* g) {
    int n = g->nOutl;
    g->nOutl = 0;                               /* before emitting: a flush may re-enter */
    if (!n) return;
    gpu_state(g, 0, NG_T_SOLID, NG_BLEND_ALPHA);
    ng_color red = { 255, 0, 0, 255 };
    for (int i = 0; i < n; i++) {
        const float* r = &g->outl[i * 4];
        float x0 = r[0], y0 = r[1], x1 = r[2], y1 = r[3];
        gpu_emit(g, x0, y0, x1, y0 + 1, 0, 0, 1, 1, red);
        gpu_emit(g, x0, y1 - 1, x1, y1, 0, 0, 1, 1, red);
        gpu_emit(g, x0, y0 + 1, x0 + 1, y1 - 1, 0, 0, 1, 1, red);
        gpu_emit(g, x1 - 1, y0 + 1, x1, y1 - 1, 0, 0, 1, 1, red);
    }
    ng_gpu_flush(g);
}

void ng_gpu_stats_reset(ng_gpu* g) { g->cQuad = g->cFlush = g->cStateBreak = g->cScissor = g->cRound = 0; g->cOutline = 0; g->nOutl = 0; }

/* ------------------------------------------------------- rounded rects ----- */
/* One rounded rect draw, frost 0 (plain) or 1 (popup glass). Not batched: a
   rounded rect is its own draw of the distance-field shader, with its own
   uniform push, so a frost and a plain rect never share one pass. */
static void gpu_round_impl(ng_gpu* g, float x, float y, float w, float h, float radius,
                           ng_color fillTop, ng_color fillBot, ng_color border, float borderW,
                           float frost) {
    if (w <= 0 || h <= 0) return;
    ng_gpu_flush(g);
    float m = 1.5f;                        /* SDF margin, in logical px */
    float quad[12] = {
        x - m, y - m,  x + w + m, y - m,  x + w + m, y + h + m,
        x - m, y - m,  x + w + m, y + h + m, x - m, y + h + m
    };
    if (g->shaderBound != 2) {
        ng_gpu_be_round_uniforms(g, g->pxW, g->pxH, g->scale);
        g->shaderBound = 2;
    }
    ng_gpu_be_round(g, quad, x, y, w, h, radius, fillTop, fillBot, border, borderW, frost);
    /* the scene hash: a round draw is not batched, so its inputs go in
       directly - the SDF quad, the three colours, the radius, the border and
       the frost gate */
    for (int i = 0; i < 12; i++) gpu_hash(g, gpu_hash_f(quad[i]));
    gpu_hash(g, gpu_hash_f(radius));
    gpu_hash(g, gpu_hash_f(borderW));
    gpu_hash(g, gpu_hash_f(frost));
    gpu_hash(g, (unsigned long long)fillTop.r | ((unsigned long long)fillTop.g << 8) |
                ((unsigned long long)fillTop.b << 16) | ((unsigned long long)fillTop.a << 24));
    gpu_hash(g, (unsigned long long)fillBot.r | ((unsigned long long)fillBot.g << 8) |
                ((unsigned long long)fillBot.b << 16) | ((unsigned long long)fillBot.a << 24));
    gpu_hash(g, (unsigned long long)border.r | ((unsigned long long)border.g << 8) |
                ((unsigned long long)border.b << 16) | ((unsigned long long)border.a << 24));
    g->cRound++;
    /* A rounded rect is not a batched quad - it is one draw of its own, with a
       distance-field shader - but its bounding rect goes on the same list. */
    if (g->outline) gpu_outline(g, x, y, x + w, y + h);
}

void ng_gpu_round(ng_gpu* g, float x, float y, float w, float h, float radius,
                    ng_color fillTop, ng_color fillBot, ng_color border, float borderW) {
    gpu_round_impl(g, x, y, w, h, radius, fillTop, fillBot, border, borderW, 0.0f);
}

void ng_gpu_round_frost(ng_gpu* g, float x, float y, float w, float h, float radius,
                        ng_color fillTop, ng_color fillBot, ng_color border, float borderW) {
    gpu_round_impl(g, x, y, w, h, radius, fillTop, fillBot, border, borderW, 1.0f);
}

/* ------------------------------------------------------------ textures ----- */
ng_tex ng_gpu_upload(ng_gpu* g, int w, int h, const unsigned char* data, int channels) {
    ng_tex t = (ng_tex)ng_gpu_be_upload(g, w, h, data, channels);
    gpu_reg_tex(g, t, w, h);
    return t;
}
void ng_gpu_update(ng_gpu* g, ng_tex tex, int w, int h, const unsigned char* data, int channels) {
    ng_gpu_be_update(g, tex, w, h, data, channels);
}
void ng_gpu_drop(ng_gpu* g, ng_tex tex) {
    if (!tex) return;
    for (int i = 0; i < g->nTexReg; i++)
        if (g->texReg[i].tex == tex) { g->texReg[i] = g->texReg[g->nTexReg - 1]; g->nTexReg--; break; }
    if (g->curTex == (int)tex) g->curTex = 0;
    ng_gpu_be_drop(g, tex);
}

/* --------------------------------------------------------------- FBOs ------ */
int ng_fbo_create(ng_gpu* g, ng_fbo* f, int w, int h) {
    f->w = w; f->h = h;
    int rc = ng_gpu_be_fbo_create(g, f, w, h);
    gpu_reg_tex(g, f->tex, w, h);
    g->clipValid = 0; g->shaderBound = 0;
    return rc;
}
void ng_fbo_free(ng_gpu* g, ng_fbo* f) {
    if (!f->fbo && !f->tex) return;
    ng_gpu_be_fbo_free(g, f);
    f->fbo = f->tex = 0;
}

void ng_gpu_readback(ng_gpu* g, int w, int h, unsigned char* out) {
    ng_gpu_flush(g);
    ng_gpu_be_readback(g, w, h, out);
}
#endif
#endif
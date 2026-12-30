/*
  ng_gpu_be_gl.h : the OpenGL backend of the ng_gpu renderer (single header).

  This is the backend seam. The batching core in ng_gpu.h - vertex batching,
  state tracking, the clip stack, the frame counters, the outline overlay, the
  quad emit/reserve - is backend-independent and shared by every backend. What
  is left here are the low-level primitives that actually touch a GPU API:
  programs and buffers, scissor, texture upload, FBOs, readback. A second
  backend (ng_gpu_be_dx11.h, for Windows/D3D11) would define the same
  ng_gpu_be_* functions; ng_gpu.h picks one at compile time via SQLO_GPU_D3D11,
  so exactly one backend is ever compiled into a binary.

  Included by ng_gpu.h under NG_GPU_IMPL - never on its own. The functions are
  static: the header is compiled inside whichever translation unit defines the
  gate, and the linker sees one copy.

  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_GPU_BE_GL_H
#define NG_GPU_BE_GL_H

#include <stddef.h>   /* offsetof, for the vertex attribute offsets */
#include "ng_gl.h"
#include "ng_shaders.h"

/* The per-device state the core does not know about (and must not): the loaded
   GL entry points, the two programs and their uniform locations, the vertex
   array/buffer objects and the framebuffer currently bound. Allocated by
   ng_gpu_be_init, hung off ng_gpu.be, freed by ng_gpu_be_free. */
typedef struct ng_gpu_be_gl {
    const ng_gl* gl;
    ngGLuint progMain, progRound, vao, vbo, vaoRound, vboRound;
    ngGLint uRes, uScale, uTex, uMode;
    ngGLint rRes, rScale, rRect, rRadius, rFillTop, rFillBot, rBorder, rBorderW;
    ngGLint rScene, rFrost;          /* the frost snapshot sampler + its gate */
    ngGLuint targetFbo;
    /* The frost snapshot's CPU-side pixels: the snapshot is read
       back into frostPx, box-blurred there (ng_frost_cpu_blur), and uploaded
       back. frostTmp is the
       horizontal pass's scratch. Both are sized with the frost texture and
       reused by every snapshot - the snapshot path never allocates. */
    unsigned char* frostPx;
    unsigned char* frostTmp;
} ng_gpu_be_gl;

static const struct ng_gpu_be_gl* ng_gpu_be_glctx(ng_gpu* g) {
    return (const struct ng_gpu_be_gl*)g->be;
}
static struct ng_gpu_be_gl* ng_gpu_be_glmut(ng_gpu* g) {
    return (struct ng_gpu_be_gl*)g->be;
}

/* ------------------------------------------------------------- shaders --- */
static const char* ng_gpu_compile(const ng_gl* gl, const char* src, ngGLenum type, ngGLuint* out) {
    ngGLuint sh = gl->CreateShader(type);
    gl->ShaderSource(sh, 1, &src, NULL);
    gl->CompileShader(sh);
    ngGLint ok = 0;
    gl->GetShaderiv(sh, NG_GL_COMPILE_STATUS, &ok);
    if (ok) { *out = sh; return NULL; }
    static char log[2048];
    gl->GetShaderInfoLog(sh, sizeof(log), NULL, log);
    return log;
}

static int ng_gpu_link(const ng_gl* gl, const char* vsrc, const char* fsrc, ngGLuint* out) {
    ngGLuint vs, fs;
    const char* err = ng_gpu_compile(gl, vsrc, NG_GL_VERTEX_SHADER, &vs);
    if (err) { fprintf(stderr, "SQLon: vertex shader: %s\n", err); return 1; }
    err = ng_gpu_compile(gl, fsrc, NG_GL_FRAGMENT_SHADER, &fs);
    if (err) { fprintf(stderr, "SQLon: fragment shader: %s\n", err); gl->DeleteShader(vs); return 1; }
    ngGLuint p = gl->CreateProgram();
    gl->AttachShader(p, vs); gl->AttachShader(p, fs);
    gl->LinkProgram(p);
    ngGLint ok = 0;
    gl->GetProgramiv(p, NG_GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl->GetProgramInfoLog(p, sizeof(log), NULL, log);
        fprintf(stderr, "SQLon: program link: %s\n", log);
        return 1;
    }
    gl->DeleteShader(vs); gl->DeleteShader(fs);
    *out = p;
    return 0;
}

/* ----------------------------------------------------------- lifecycle --- */
/* ctx is the platform's loaded-entry-point table (const ng_gl* in this
   backend); the core hands it through opaquely. */
static int ng_gpu_be_init(ng_gpu* g, const void* ctx) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)calloc(1, sizeof(*b));
    if (!b) return 1;
    b->gl = (const ng_gl*)ctx;
    g->be = b;
    const ng_gl* gl = b->gl;

    if (ng_gpu_link(gl, ng_sh_main_vs, ng_sh_main_fs, &b->progMain)) return 2;
    if (ng_gpu_link(gl, ng_sh_round_vs, ng_sh_round_fs, &b->progRound)) return 2;

    b->uRes   = gl->GetUniformLocation(b->progMain, "uRes");
    b->uScale = gl->GetUniformLocation(b->progMain, "uScale");
    b->uTex   = gl->GetUniformLocation(b->progMain, "uTex");
    b->uMode  = gl->GetUniformLocation(b->progMain, "uMode");
    b->rRes    = gl->GetUniformLocation(b->progRound, "uRes");
    b->rScale  = gl->GetUniformLocation(b->progRound, "uScale");
    b->rRect   = gl->GetUniformLocation(b->progRound, "uRect");
    b->rRadius = gl->GetUniformLocation(b->progRound, "uRadius");
    b->rFillTop= gl->GetUniformLocation(b->progRound, "uFillTop");
    b->rFillBot= gl->GetUniformLocation(b->progRound, "uFillBot");
    b->rBorder = gl->GetUniformLocation(b->progRound, "uBorder");
    b->rBorderW= gl->GetUniformLocation(b->progRound, "uBorderW");
    b->rScene  = gl->GetUniformLocation(b->progRound, "uScene");
    b->rFrost  = gl->GetUniformLocation(b->progRound, "uFrost");

    gl->GenVertexArrays(1, &b->vao);
    gl->BindVertexArray(b->vao);
    gl->GenBuffers(1, &b->vbo);
    gl->BindBuffer(NG_GL_ARRAY_BUFFER, b->vbo);
    gl->BufferData(NG_GL_ARRAY_BUFFER, (ngGLsizeiptr)sizeof(ng_vertex) * g->maxQuads * 6, NULL, NG_GL_DYNAMIC_DRAW);
    gl->EnableVertexAttribArray(0);
    gl->VertexAttribPointer(0, 2, NG_GL_FLOAT, NG_GL_FALSE, sizeof(ng_vertex), (const void*)offsetof(ng_vertex, x));
    gl->EnableVertexAttribArray(1);
    gl->VertexAttribPointer(1, 2, NG_GL_FLOAT, NG_GL_FALSE, sizeof(ng_vertex), (const void*)offsetof(ng_vertex, u));
    gl->EnableVertexAttribArray(2);
    gl->VertexAttribPointer(2, 4, NG_GL_UNSIGNED_BYTE, NG_GL_TRUE, sizeof(ng_vertex), (const void*)offsetof(ng_vertex, r));

    gl->GenVertexArrays(1, &b->vaoRound);
    gl->BindVertexArray(b->vaoRound);
    gl->GenBuffers(1, &b->vboRound);
    gl->BindBuffer(NG_GL_ARRAY_BUFFER, b->vboRound);
    gl->BufferData(NG_GL_ARRAY_BUFFER, (ngGLsizeiptr)sizeof(float) * 2 * 6, NULL, NG_GL_DYNAMIC_DRAW);
    gl->EnableVertexAttribArray(0);
    gl->VertexAttribPointer(0, 2, NG_GL_FLOAT, NG_GL_FALSE, 2 * sizeof(float), NULL);

    gl->BindVertexArray(0);
    gl->PixelStorei(NG_GL_UNPACK_ALIGNMENT, 1);
    gl->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    return 0;
}

static void ng_gpu_be_free(ng_gpu* g) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->DeleteBuffers(1, &b->vbo);
    gl->DeleteBuffers(1, &b->vboRound);
    gl->DeleteVertexArrays(1, &b->vao);
    gl->DeleteVertexArrays(1, &b->vaoRound);
    gl->DeleteProgram(b->progMain);
    gl->DeleteProgram(b->progRound);
    free(b->frostPx);   /* defensive: ng_gpu_free retires the frost fbo first */
    free(b->frostTmp);  /* (which NULLs these); idempotent either way */
    free(b);
    g->be = NULL;
}

/* the renderer string the log prints (GL_RENDERER here) */
static const char* ng_gpu_be_name(ng_gpu* g) {
    return (const char*)ng_gpu_be_glctx(g)->gl->GetString(NG_GL_RENDERER);
}

/* make sure queued work has landed - the screenshot path needs it before readback */
static void ng_gpu_be_finish(ng_gpu* g) {
    ng_gpu_be_glctx(g)->gl->Finish();
}

/* ------------------------------------------------------------- targets --- */
static void ng_gpu_be_set_target(ng_gpu* g, ng_tex fbo, int pxW, int pxH) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->BindFramebuffer(NG_GL_FRAMEBUFFER, (ngGLuint)fbo);
    b->targetFbo = (ngGLuint)fbo;
    gl->Viewport(0, 0, pxW, pxH);
}

static void ng_gpu_be_clear(ng_gpu* g, ng_color c) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    gl->ClearColor(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
    gl->Clear(NG_GL_COLOR_BUFFER_BIT);
}

/* The clip rect in LOGICAL pixels; this backend owns the pixel conversion and
   GL's bottom-origin y flip. (w < 0 / h < 0 clamp to 0, as before.) */
static void ng_gpu_be_scissor(ng_gpu* g, int x, int y, int w, int h, int on) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    if (!on) {
        gl->Disable(NG_GL_SCISSOR_TEST);
        return;
    }
    float s = g->scale;
    int px = (int)(x * s), py = (int)(y * s);
    int pw = (int)(w * s), ph = (int)(h * s);
    if (pw < 0) pw = 0;
    if (ph < 0) ph = 0;
    gl->Enable(NG_GL_SCISSOR_TEST);
    gl->Scissor(px, g->pxH - (py + ph), pw, ph);
}

/* --------------------------------------------------------------- draws --- */
/* bind the main program and push the per-target uniforms; called by the core
   only when the main program is not the one already bound */
static void ng_gpu_be_main_uniforms(ng_gpu* g, int pxW, int pxH, float scale) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->UseProgram(b->progMain);
    gl->Uniform2f(b->uRes, (float)pxW, (float)pxH);
    gl->Uniform2f(b->uScale, scale, scale);
    gl->Uniform1i(b->uTex, 0);
    gl->ActiveTexture(NG_GL_TEXTURE0);
}

/* upload the batch and draw it: sampling mode, texture and blend state are
   applied per batch, exactly as the batching core decided them */
static void ng_gpu_be_draw(ng_gpu* g, const ng_vertex* verts, int n,
                           ng_tex tex, int mode, int blend) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->BindVertexArray(b->vao);
    gl->BindBuffer(NG_GL_ARRAY_BUFFER, b->vbo);
    gl->BufferSubData(NG_GL_ARRAY_BUFFER, 0, (ngGLsizeiptr)sizeof(ng_vertex) * n, verts);
    gl->Uniform1i(b->uMode, mode);
    gl->BindTexture(NG_GL_TEXTURE_2D, (ngGLuint)tex);
    switch (blend) {
        case NG_BLEND_NONE:  gl->Disable(NG_GL_BLEND); break;
        case NG_BLEND_ALPHA: gl->Enable(NG_GL_BLEND);  gl->BlendFunc(NG_GL_SRC_ALPHA, NG_GL_ONE_MINUS_SRC_ALPHA); break;
        case NG_BLEND_MOD:   gl->Enable(NG_GL_BLEND);  gl->BlendFunc(NG_GL_ZERO, NG_GL_SRC_COLOR); break;
        case NG_BLEND_ADD:   gl->Enable(NG_GL_BLEND);  gl->BlendFunc(NG_GL_ONE, NG_GL_ONE); break;
        case NG_BLEND_PREMUL: gl->Enable(NG_GL_BLEND); gl->BlendFunc(NG_GL_ONE, NG_GL_ONE_MINUS_SRC_ALPHA); break;
    }
    gl->DrawArrays(NG_GL_TRIANGLES, 0, n);
}

/* bind the rounded-rect program and push the per-target uniforms; called by
   the core only when it is not the one already bound */
static void ng_gpu_be_round_uniforms(ng_gpu* g, int pxW, int pxH, float scale) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->UseProgram(b->progRound);
    gl->Uniform2f(b->rRes, (float)pxW, (float)pxH);
    gl->Uniform2f(b->rScale, scale, scale);
    /* the frost snapshot always lives on unit 0 - the only texture unit this
       renderer uses (be_main_uniforms pins TEXTURE0); be_round binds the
       texture per draw and uFrost gates the shader's blur */
    gl->Uniform1i(b->rScene, 0);
}

/* one rounded rect: the SDF uniforms, the six-vertex quad. frost is the
   popup-surface gate (0 plain, 1 frost fill) - a per-rect uniform like the
   rest, because every rounded rect is its own draw. Every rounded rect emits
   straight-alpha colour, so every one blends SRC_ALPHA / 1-SRC_ALPHA - the
   same fixed-point blend the DX11 backend runs on its ALPHA state. */
static void ng_gpu_be_round(ng_gpu* g, const float* quad, float x, float y, float w, float h,
                            float radius, ng_color fillTop, ng_color fillBot,
                            ng_color border, float borderW, float frost) {
    struct ng_gpu_be_gl* b = (struct ng_gpu_be_gl*)g->be;
    const ng_gl* gl = b->gl;
    gl->Enable(NG_GL_BLEND);
    gl->BlendFunc(NG_GL_SRC_ALPHA, NG_GL_ONE_MINUS_SRC_ALPHA);
    gl->Uniform4f(b->rRect, x, y, w, h);
    gl->Uniform1f(b->rRadius, radius);
    gl->Uniform4f(b->rFillTop, fillTop.r / 255.0f, fillTop.g / 255.0f, fillTop.b / 255.0f, fillTop.a / 255.0f);
    gl->Uniform4f(b->rFillBot, fillBot.r / 255.0f, fillBot.g / 255.0f, fillBot.b / 255.0f, fillBot.a / 255.0f);
    gl->Uniform4f(b->rBorder, border.r / 255.0f, border.g / 255.0f, border.b / 255.0f, border.a / 255.0f);
    gl->Uniform1f(b->rBorderW, borderW);
    /* frost: a popup fill samples the scene snapshot (g->frost, taken by
       ng_gpu_frost_scene just before this surface started). Unit 0 is the
       only unit in use; binding here replaces whatever the last batch left
       there, and the next be_draw rebinds its own atlas. Plain rects (frost
       0) and a missing snapshot bind nothing and leave uFrost at 0. */
    int frostOn = (frost > 0.0f && g->frost.tex) ? 1 : 0;
    gl->BindTexture(NG_GL_TEXTURE_2D, frostOn ? g->frost.tex : 0);
    gl->Uniform1f(b->rFrost, frostOn ? 1.0f : 0.0f);
    gl->BindVertexArray(b->vaoRound);
    gl->BindBuffer(NG_GL_ARRAY_BUFFER, b->vboRound);
    gl->BufferSubData(NG_GL_ARRAY_BUFFER, 0, sizeof(float) * 12, quad);
    gl->DrawArrays(NG_GL_TRIANGLES, 0, 6);
}

/* ------------------------------------------------------------ textures --- */
static ngGLuint ng_gpu_be_upload(ng_gpu* g, int w, int h, const unsigned char* data, int channels) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    ngGLuint t = 0;
    /* glyph atlases are R8 (plain coverage) or RGB8 (one sub-sample per channel,
       which is what keeps sub-pixel placement visible as colour); sprites are RGBA */
    ngGLenum internal = (channels == 1) ? NG_GL_R8 : (channels == 3) ? NG_GL_RGB8 : NG_GL_RGBA8;
    ngGLenum format   = (channels == 1) ? NG_GL_RED : (channels == 3) ? NG_GL_RGB   : NG_GL_RGBA;
    gl->GenTextures(1, &t);
    gl->BindTexture(NG_GL_TEXTURE_2D, t);
    gl->PixelStorei(NG_GL_UNPACK_ALIGNMENT, 1);
    gl->TexImage2D(NG_GL_TEXTURE_2D, 0, internal, w, h, 0, format, NG_GL_UNSIGNED_BYTE, data);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_MIN_FILTER, NG_GL_NEAREST);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_MAG_FILTER, NG_GL_NEAREST);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_WRAP_S, NG_GL_CLAMP_TO_EDGE);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_WRAP_T, NG_GL_CLAMP_TO_EDGE);
    return t;
}
static void ng_gpu_be_update(ng_gpu* g, ng_tex tex, int w, int h, const unsigned char* data, int channels) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    gl->BindTexture(NG_GL_TEXTURE_2D, (ngGLuint)tex);
    gl->PixelStorei(NG_GL_UNPACK_ALIGNMENT, 1);
    gl->TexSubImage2D(NG_GL_TEXTURE_2D, 0, 0, 0, w, h,
                      (channels == 1) ? NG_GL_RED : (channels == 3) ? NG_GL_RGB : NG_GL_RGBA,
                      NG_GL_UNSIGNED_BYTE, data);
}
static void ng_gpu_be_drop(ng_gpu* g, ng_tex tex) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    ngGLuint t = (ngGLuint)tex;
    gl->DeleteTextures(1, &t);
}

/* --------------------------------------------------------------- FBOs ------ */
static int ng_gpu_be_fbo_create(ng_gpu* g, ng_fbo* f, int w, int h) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    gl->GenTextures(1, &f->tex);
    gl->BindTexture(NG_GL_TEXTURE_2D, f->tex);
    gl->TexImage2D(NG_GL_TEXTURE_2D, 0, NG_GL_RGBA8, w, h, 0, NG_GL_RGBA, NG_GL_UNSIGNED_BYTE, NULL);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_MIN_FILTER, NG_GL_NEAREST);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_MAG_FILTER, NG_GL_NEAREST);
    gl->GenFramebuffers(1, &f->fbo);
    gl->BindFramebuffer(NG_GL_FRAMEBUFFER, f->fbo);
    gl->FramebufferTexture2D(NG_GL_FRAMEBUFFER, NG_GL_COLOR_ATTACHMENT0, NG_GL_TEXTURE_2D, f->tex, 0);
    ngGLenum st = gl->CheckFramebufferStatus(NG_GL_FRAMEBUFFER);
    return st == NG_GL_FRAMEBUFFER_COMPLETE ? 0 : 1;
}
static void ng_gpu_be_fbo_free(ng_gpu* g, ng_fbo* f) {
    struct ng_gpu_be_gl* b = ng_gpu_be_glmut(g);
    const ng_gl* gl = b->gl;
    gl->DeleteFramebuffers(1, &f->fbo);
    gl->DeleteTextures(1, &f->tex);
    if (f == &g->frost) {   /* the frost snapshot's CPU blur scratch dies with it */
        free(b->frostPx); b->frostPx = NULL;
        free(b->frostTmp); b->frostTmp = NULL;
    }
}

/* The frost snapshot's texture: an FBO texture like any other, but created
   without disturbing the frame - ng_gpu_be_fbo_create binds the new target,
   so the previous one goes back before returning - and wrapped CLAMP_TO_EDGE
   so the shader's single sample at the screen edge clamps instead of
   wrapping. The NEAREST filter fbo_create sets is what the shader's point
   sample uses. The CPU blur scratch (frostPx/frostTmp) is sized here, once,
   with the texture. */
static int ng_gpu_be_frost_create(ng_gpu* g, ng_fbo* f, int w, int h) {
    struct ng_gpu_be_gl* b = ng_gpu_be_glmut(g);
    const ng_gl* gl = b->gl;
    ngGLuint prev = b->targetFbo;
    size_t nb = (size_t)w * (size_t)h * 4;
    b->frostPx = (unsigned char*)malloc(nb);
    b->frostTmp = (unsigned char*)malloc(nb);
    if (!b->frostPx || !b->frostTmp) {
        free(b->frostPx); b->frostPx = NULL;
        free(b->frostTmp); b->frostTmp = NULL;
        return 1;
    }
    if (ng_gpu_be_fbo_create(g, f, w, h)) {
        free(b->frostPx); b->frostPx = NULL;
        free(b->frostTmp); b->frostTmp = NULL;
        return 1;
    }
    gl->BindTexture(NG_GL_TEXTURE_2D, f->tex);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_WRAP_S, NG_GL_CLAMP_TO_EDGE);
    gl->TexParameteri(NG_GL_TEXTURE_2D, NG_GL_TEXTURE_WRAP_T, NG_GL_CLAMP_TO_EDGE);
    gl->BindFramebuffer(NG_GL_FRAMEBUFFER, prev);
    return 0;
}
/* Copy the current target into the frost texture and diffuse it on the CPU:
   a NEAREST blit lands the scene in the snapshot texture, glReadPixels brings
   it down, ng_frost_blur_rect box-blurs the sampling rect (the diffusion - the
   round shader only reads the result, one texel per fragment, and only inside
   the popup quad's footprint), and the rect's blurred rows go back up through
   a sub-rect TexSubImage2D. The blit and the read stay whole: the full-window
   snapshot is the source of truth the rect's edge taps read from. The read is
   bottom-up like every GL readback and the box kernel is symmetric, so
   blurring in storage order is the same blur as in image order: texel row k
   still carries screen row k (counted from the bottom), which is what the
   round FS's gl_FragCoord sample expects - the rect arrives in image
   (y-down) coordinates and is flipped to storage rows here. The frame's own
   binding goes back afterwards. */
static void ng_gpu_be_frost_snapshot(ng_gpu* g, int rx, int ry, int rw, int rh) {
    struct ng_gpu_be_gl* b = ng_gpu_be_glmut(g);
    const ng_gl* gl = b->gl;
    gl->BindFramebuffer(NG_GL_READ_FRAMEBUFFER, b->targetFbo);
    gl->BindFramebuffer(NG_GL_DRAW_FRAMEBUFFER, g->frost.fbo);
    gl->BlitFramebuffer(0, 0, g->pxW, g->pxH, 0, 0, g->pxW, g->pxH,
                        NG_GL_COLOR_BUFFER_BIT, NG_GL_NEAREST);
    if (b->frostPx && b->frostTmp && g->frost.w > 0 && g->frost.h > 0) {
        gl->BindFramebuffer(NG_GL_READ_FRAMEBUFFER, g->frost.fbo);
        gl->ReadPixels(0, 0, g->frost.w, g->frost.h, NG_GL_RGBA, NG_GL_UNSIGNED_BYTE, b->frostPx);
        int sy = g->pxH - (ry + rh);   /* image (y-down) rect -> storage rows */
        ng_frost_blur_rect(b->frostPx, b->frostTmp, g->frost.w, g->frost.h,
                           rx, sy, rw, rh);
        gl->BindTexture(NG_GL_TEXTURE_2D, g->frost.tex);
        gl->PixelStorei(NG_GL_UNPACK_ALIGNMENT, 1);
        gl->TexSubImage2D(NG_GL_TEXTURE_2D, 0, rx, sy, rw, rh,
                          NG_GL_RGBA, NG_GL_UNSIGNED_BYTE, b->frostPx);
    }
    gl->BindFramebuffer(NG_GL_FRAMEBUFFER, b->targetFbo);
}

static void ng_gpu_be_readback(ng_gpu* g, int w, int h, unsigned char* out) {
    const ng_gl* gl = ng_gpu_be_glctx(g)->gl;
    gl->Finish();
    gl->PixelStorei(NG_GL_UNPACK_ALIGNMENT, 1);
    gl->ReadPixels(0, 0, w, h, NG_GL_RGBA, NG_GL_UNSIGNED_BYTE, out);
    /* GL readback is bottom-up: flip rows so out is in image (y-down) order */
    size_t row = (size_t)w * 4;
    unsigned char tmp[4096];
    for (int r = 0; r < h / 2; r++) {
        unsigned char* a = out + (size_t)r * row;
        unsigned char* b = out + (size_t)(h - 1 - r) * row;
        for (size_t o = 0; o < row; o += sizeof(tmp)) {
            size_t n = row - o < sizeof(tmp) ? row - o : sizeof(tmp);
            memcpy(tmp, a + o, n);
            memmove(a + o, b + o, n);
            memcpy(b + o, tmp, n);
        }
    }
}

#endif /* NG_GPU_BE_GL_H */
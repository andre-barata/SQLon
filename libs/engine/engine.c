/*
SQLon - engine.c
The one translation unit that builds libengine.a. Gate rule: DOC.md - single-header
modules, one gate per binary. This file defines all five NG_<MODULE>_IMPL gates,
so `ar` sees one object exporting the whole engine:

    ng_gl_load (ng_gl.h) | ng_gpu_* (ng_gpu.h) | ng_text_* (ng_text.h)
    ng_res_* (ng_res.h)  | ng_inflate_* (ng_inflate.h, pulled in by ng_res.h)

The tests stay self-contained: they define whichever gates they need in their own
TU (test/stub_gpu.c for GL+GPU) and do not link the archive.
*/
#define NG_GL_IMPL
#define NG_GPU_IMPL
#define NG_TEXT_IMPL
#define NG_INFLATE_IMPL
#define NG_RES_IMPL

#include "ng_gl.h"
#include "ng_gpu.h"
#include "ng_inflate.h"
#include "ng_text.h"
#include "ng_res.h"

/* The one shared copies of th_pal and ng_anim_off; the rationale is in
   ng_config.h's extern comments. */
ng_theme th_pal = th_darkT;

int ng_anim_off = 0;
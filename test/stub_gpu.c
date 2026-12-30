/* SQLon - link support for unit tests that use the text engine's CPU side
   (font baking, metrics, caret mapping) without ever touching a GL context.
   The GPU functions are referenced by ng_text.h/res.h but never called on that
   path, so these definitions only have to exist. */
#define NG_GL_IMPL
#include "ng_gl.h"
#define NG_GPU_IMPL
#include "ng_gpu.h"

/* The live theme palette (ng_config.h), for the suites that link this stub
   instead of the engine archive: the one copy, the way engine.c carries it. */
ng_theme th_pal = th_darkT;

/* The animated-transitions setting (ng_config.h), for the suites that link
   this stub instead of the engine archive: the one copy, the way the palette
   above is. */
int ng_anim_off = 0;

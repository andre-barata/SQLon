# libs/engine — the rendering and resource engine

`libengine.a` is the half of the program that has no idea a database exists:
the GL entry-point table, the batched quad/SDF renderer, the font atlas and
text runs, the embedded-resource accessors, and the RFC 1951 decoder the
resources are stored with. It is built from **one translation unit**,
`engine.c`, which defines the implementation gates once and includes the
headers:

```
#define NG_GL_IMPL
#define NG_GPU_IMPL
#define NG_TEXT_IMPL
#define NG_INFLATE_IMPL
#define NG_RES_IMPL
```

Nothing in this directory includes anything from `src/` — the engine is the
bottom layer, and the dependency only ever points up.

## Modules

| header | provides | gate |
|---|---|---|
| `ng_common.h` | strings, the undo text document, UTF-8 helpers (incl. stepping back from a caret), the word rule, easing curves, hashing | none — always `static`, see below |
| `ng_config.h` | every tunable: metrics, theme colours, animation timings, dialect constants | none — declarations and macros only |
| `ng_gl.h` | the GL function-pointer table, loaded at runtime (`ng_gl_load`) | `NG_GL_IMPL` |
| `ng_shaders.h` | the GLSL sources: batched quads + SDF rounded rects | none — `static const` strings, one copy per TU by design |
| `ng_gpu.h` | the batching renderer: quads, SDF rounded rects, outlines, scissor clipping, offscreen FBOs, read-back, cursor | `NG_GPU_IMPL` |
| `ng_text.h` | font atlas (stb_truetype), sub-pixel text runs, rich runs, hit testing, size lists | `NG_TEXT_IMPL` |
| `ng_res.h` | accessors for the embedded fonts and icon sheets, CRC-checked | `NG_RES_IMPL` (pulls in `ng_inflate.h`) |
| `ng_res_data.h` | **generated** — the resource bytes, subset + deflated, written by `tools/bin2c.py` (`make resources`) | none — data only |
| `ng_inflate.h` | RFC 1951 decoder (no zlib dependency) | `NG_INFLATE_IMPL` |

The `ng_gpu.h` core calls `ng_gpu_be_*` primitives that exactly one backend
defines per build: OpenGL by default - also the headless/EGL build's - or
Direct3D 11 when `SQLO_GPU_D3D11` selects it, the Windows deliverable's backend.

## The IMPL gate, and the one rule

Each gated header carries declarations and types in its always-visible
section, and the definitions inside a `#ifdef NG_<MODULE>_IMPL` block at
the bottom. A translation unit that defines the gate before including the
header compiles the definitions; every other TU sees only the prototypes.

**The rule: exactly one TU per binary may define a given gate.** `engine.c`
defines all five, so anything that links `libengine.a` must not define any of
them itself — two copies of the same symbol in one link is the one failure
this layout exists to prevent. The application's two mains honour this (they
define only `SQLO_HOST_IMPL`, which lives in `src/host.h`), and the tests
that need engine code define the gates they want in their own TU and link
`test/stub_gpu.o` instead of the archive.

`ng_common.h` is the deliberate exception: its helpers are small, always
`NG_MAYBE_UNUSED static`, and a per-TU copy costs nothing — there is no
gate and nothing to get wrong. `ng_shaders.h` is the same shape: strings, not
code.

## Build and link

The Makefile builds `$(BUILD)/engine.o` and archives it (the triple
 directory, e.g. `build/linux-x64/`):

```
make build/linux-x64/libengine.a
```

The application links it after the app TU and before the data layer:

```
$(CC) $(CFLAGS) src/main_desktop.c build/linux-x64/sqlite3.o build/linux-x64/libengine.a build/linux-x64/libdata.a -o ...
```

`engine.o` has no undefined symbols beyond libc and libm, and it does not
call out of the archive: everything it needs is in here. The one symbol the
layer above owes it is nothing — the engine is a leaf.

The sanitizer build keeps its own copy (`build/asan_engine.o` →
`build/asan_libengine.a`, compiled with `$(ASANF)`), so `make session-asan`
instruments the engine like everything else it runs.

## Generated file: ng_res_data.h

`ng_res_data.h` is not hand-written. `make resources` runs `tools/bin2c.py`
over the subset deflated fonts (`gen/fonts/`, produced by `tools/mksubset.py`
from `res/`) and the two icon sheets, and writes the C array here. The
subset is bounded by the codepoints `ng_ranges_common` in `ng_text.h`
actually bakes, and `test/test_atlas.c` hashes every baked codepoint against
`test/atlas.sha`, so a resource change that moves a pixel fails `make test`
rather than passing unnoticed.

/*
  ng_shaders.h : GLSL 330 sources used by SQLon.

  Program A (ng_sh_main)   - the work-horse: batched quads, either solid colour,
                               sampled with a single-channel glyph coverage atlas, or
                               sampled with an RGBA sprite atlas.
  Program B (ng_sh_round)  - signed-distance rounded rectangles with an optional
                               vertical gradient fill and 1px border (buttons, tabs,
                               dialogs, pills); popup surfaces additionally get the
                               frost fill (uFrost) and a solid border contour. Used for
                               the "modern" look.

  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_SHADERS_H
#define NG_SHADERS_H

/* ------------------------------------------------------------------ main --- */
static const char* ng_sh_main_vs =
"#version 330 core\n"
"layout(location=0) in vec2  aPos;      /* logical pixels, origin top-left */\n"
"layout(location=1) in vec2  aUV;       /* texture coordinates */\n"
"layout(location=2) in vec4  aColor;    /* rgba, normalized bytes */\n"
"uniform vec2 uRes;                      /* framebuffer size in pixels */\n"
"uniform vec2 uScale;                    /* logical px -> framebuffer px */\n"
"out vec4 vColor;\n"
"out vec2 vUV;\n"
"void main(){\n"
"    vec2  p   = aPos * uScale;\n"
"    vec2  ndc = (p / uRes) * 2.0 - 1.0;\n"
"    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);\n"
"    vColor = aColor;\n"
"    vUV    = aUV;\n"
"}\n";

static const char* ng_sh_main_fs =
"#version 330 core\n"
"in vec4 vColor;\n"
"in vec2 vUV;\n"
"uniform sampler2D uTex;\n"
"uniform int uMode;   // 0=solid, 1=glyph coverage, 2=RGBA sprite\n"
"out vec4 frag;\n"
"void main(){\n"
"    if (uMode == 0)      frag = vColor;\n"
"    // glyph coverage. The atlas holds one horizontal sub-sample of the glyph per\n"
"    // channel, so the multiply must stay per-channel: that is what keeps a glyph\n"
"    // placed at a third-of-a-pixel position, and it shows as colour on stem edges.\n"
"    else if (uMode == 1) frag = vec4(vColor.rgb * texture(uTex, vUV).rgb, vColor.a);\n"
"    else                 frag = vColor * texture(uTex, vUV);\n"
"}\n";

/* --------------------------------------------------------- rounded rect ---- */
static const char* ng_sh_round_vs =
"#version 330 core\n"
"layout(location=0) in vec2 aPos;\n"
"uniform vec2 uRes;\n"
"uniform vec2 uScale;\n"
"out vec2 vPix;\n"
"void main(){\n"
"    vec2 p = aPos * uScale;\n"
"    vPix = p;\n"
"    vec2 ndc = (p / uRes) * 2.0 - 1.0;\n"
"    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);\n"
"}\n";

static const char* ng_sh_round_fs =
"#version 330 core\n"
"in vec2 vPix;\n"
"uniform vec4  uRect;        /* x, y, w, h in logical px (y down) */\n"
"uniform vec2  uRes;         /* framebuffer size in px */\n"
"uniform vec2  uScale;       /* logical -> fb scale (x, y) */\n"
"uniform float uRadius;\n"
"uniform vec4  uFillTop;\n"
"uniform vec4  uFillBot;\n"
"uniform vec4  uBorder;      /* rgba; alpha 0 disables */\n"
"uniform float uBorderW;\n"
"uniform sampler2D uScene;   /* the frost snapshot: the frame as it stood when this\n"
"                               popup began drawing, screen-sized, same orientation */\n"
"uniform float uFrost;       /* 0 = plain fill, 1 = blur-sample uScene (popup fills) */\n"
"out vec4 frag;\n"
"float sdRound(vec2 p, vec2 b, float r){\n"
"    vec2 q = abs(p) - b + r;\n"
"    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;\n"
"}\n"
"float inside(float d, float aa){ return clamp(d / aa + 0.5, 0.0, 1.0); }\n"
"/* The frost read (revamp 8): the diffusion moved to the CPU - the snapshot\n"
"   arrives pre-blurred (ng_frost_cpu_blur in ng_gpu.h: the same box blur on\n"
"   both backends' staging copies before the texture is written), so the\n"
"   shader does ONE texelFetch of the fragment's own pixel and lifts it\n"
"   toward the milky scatter white. The VM's WARP driver collapses any round\n"
"   FS that reads the frost SRV more than once - the multi-tap versions\n"
"   rendered blur~0 while a single read at the same coordinates returned\n"
"   scene content - and one read is all the CPU-side diffusion needs. Same\n"
"   coordinates as the old taps: gl_FragCoord is y-up and the snapshot\n"
"   carries the target's own orientation, so this is the screen pixel the\n"
"   fragment is in, clamped at the edge. */\n"
"const vec3  NG_FROST_MILKY = vec3(0.555294, 0.562353, 0.571765); /* cool gray 142,143,146 (60% of prior 236,239,243),\n"
"   the diffuse scatter light a frosted surface gives back */\n"
"const float NG_FROST_MILKY_LIFT = 0.22;   /* how much of the fill is scatter */\n"
"vec3 frostRead(vec2 pix){\n"
"    ivec2 base = ivec2(floor(pix - 0.5));\n"
"    ivec2 ir = ivec2(uRes) - 1;\n"
"    return texelFetch(uScene, clamp(base, ivec2(0, 0), ir), 0).rgb;\n"
"}\n"
"void main(){\n"
"    float s = uScale.x;\n"
"    /* uRect is y-down logical px, vPix is y-down framebuffer px */\n"
"    vec2  c = (uRect.xy + uRect.zw * 0.5) * uScale;\n"
"    vec2  b = (uRect.zw * 0.5) * uScale;\n"
"    float r = max(uRadius * s, 0.01);\n"
"    float d = sdRound(vPix - c, b, r);\n"
"    float aa = max(0.5 * s, 0.5);\n"
"    float cover = 1.0 - inside(d, aa);\n"
"    if (cover <= 0.0) discard;\n"
"    float t = clamp((vPix.y - uRect.y * s) / max(uRect.w * s, 1.0), 0.0, 1.0);\n"
"    vec4 fill = mix(uFillTop, uFillBot, t);\n"
"    /* frost: the popup fill is glass - the CPU-blurred scene through it,\n"
"       lifted toward the milky scatter white.\n"
"       gl_FragCoord is y-up and the snapshot carries the target's own\n"
"       orientation, so this samples the same screen pixel the fragment is\n"
"       in; uFrost is 1 only on popup surfaces with a snapshot. The fill's own\n"
"       alpha is the glass opacity: the scene enters only through the\n"
"       transmission 1 - a, mixed over the panel's own colour, so the token's\n"
"       rgb and alpha together decide how much of the window reads through -\n"
"       the old form replaced rgb with the scene outright and the token's\n"
"       alpha then moved show-through by a quarter of its range. */\n"
"    if (uFrost > 0.0)\n"
"        fill.rgb = mix(fill.rgb, mix(frostRead(gl_FragCoord.xy), NG_FROST_MILKY, NG_FROST_MILKY_LIFT), 1.0 - fill.a);\n"
"    vec4 outc = fill;\n"
"    float band = 0.0;\n"
"    if (uBorder.a > 0.0 && uBorderW > 0.0) {\n"
"        float bw = uBorderW * s;\n"
"        band = clamp(inside(d + bw, aa) - inside(d, aa), 0.0, 1.0);\n"
"        outc = mix(fill, uBorder, band);\n"
"    }\n"
"    /* The solid contour (popup surfaces only): on a frost surface the border\n"
"       ring is the contour - the border colour at its full alpha with a crisp\n"
"       edge on both sides, so the surface's silhouette is the contour alone\n"
"       and the glass shows through inside it. The fill's own edge AA - the\n"
"       partial-alpha pixels just outside the ring - is discarded there, so\n"
"       nothing softens the silhouette; the glass inside the ring is opaque.\n"
"       Plain rects (uFrost 0) keep the soft edge they always had. A frost\n"
"       fragment carries coverage 1: the transmission already happened inside\n"
"       fill.rgb, and blending the fill over the live scene a second time\n"
"       would leak the window through sharp on top of the frost. */\n"
"    float oa = (uFrost > 0.0) ? 1.0 : outc.a;\n"
"    vec4 res = vec4(outc.rgb, oa * cover);\n"
"    if (uFrost > 0.0 && band > 0.0)\n"
"        res = vec4(uBorder.rgb, uBorder.a);\n"
"    if (uFrost > 0.0 && band <= 0.0 && cover < 1.0) discard;\n"
"    frag = res;\n"
"}\n";

#endif /* NG_SHADERS_H */

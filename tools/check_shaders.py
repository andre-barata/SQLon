#!/usr/bin/env python3
"""check_shaders.py - the structural twin linter for the GLSL/HLSL shader pair.

POLICY: ng_shaders.h (GLSL 330) and ng_shaders_dx11.h
(HLSL) are byte-twins - the same two programs ported line for line, so both
backends emit the same pixels by construction. This tool makes that discipline
tool-enforced: it parses both headers as paired stages (main_vs/main_fs/
round_vs/round_fs), normalizes ONLY the registered dialect spellings below,
and diffs the remaining token streams. ANY unexplained divergence fails with
a line-level diff - that is what catches the coordinate/uniform misuse class
(the historical i.pos-vs-i.pix bug) that no compiler will ever flag, because
both sides compile fine on their own.

REGISTERED NORMALIZATIONS (the only differences allowed between the twins):
  dialect spelling (math is token-identical after mapping)
    - vec2/vec3/vec4/ivecN  <->  float2/float3/float4/intN
    - uniform/constant declaration spelling (GL 'uniform vec2 uRes;' <->
      HLSL cbuffer 'float2 uRes;'; sampler2D <-> Texture2D; layout(location=N)
      in <-> struct fields with POSITION/TEXCOORD0/COLOR0 semantics; out <->
      SV_Position plumbing; 'frag =' <-> 'return'; #version <-> nothing)
    - mix( <-> lerp(
    - texture(uTex, uv) <-> uTex.Sample(uSamp, uv)  (the SamplerState is a
      bound object with no GLSL 330 counterpart - dropped, registered)
    - texelFetch(uScene, C, lod) <-> uScene.Load(int3(C, lod))  (coordinates
      and LOD must match token-for-token, or the TEXLOAD args diverge and the
      diff fails - this is the sanctioned texture-call spelling mapping)
    - float(E) / uint(E) casts <-> (float)(E) / (uint)(E) casts, both
      canonicalized to '( cast ) ( arg )' with the argument matched and
      normalized recursively
    - 0.22f <-> 0.22 (HLSL float suffix)
  the ONE sanctioned semantic difference
    - GL's gl_FragCoord.y vs HLSL's y-down SV_Position/pix:
      gl_FragCoord.xy <-> i.pix (the snapshot texture carries each target's
      own orientation, so both sides sample the fragment's own pixel). Any
      other spelling of a flip diverges and fails.
  Everything else must match token-for-token after those mappings.

VALIDATION PAIR (local, no VM): this tool is the STRUCTURE half;
tools/gen_dxbc_local.py (FXC d3dcompiler_43 under wine; gen_dxbc.py on the VM
is the canonical blob route) is the COMPILE half. check-shaders proves the
twins say the same thing; gen_dxbc_local proves the HLSL compiles and stamps
ng_shaders_dxbc.h with this file's sha256 (also verified here). Together they
are the local validation pair - no separate check_hs.py is needed or wanted.

ALSO CHECKED (binding drift):
  - NG_DXBC_SRC_SHA256 in ng_shaders_dxbc.h == sha256(ng_shaders_dx11.h)
  - every uniform referenced in the HLSL appears in ng_gpu_be_dx11.h (exact
    name or its C field alias: uRect->rect, uRes->res, uFillTop->fillTop,
    uTex->tex, ... - the backend pushes via cb fields, not GL-style names)
  - every GL uniform appears in ng_gpu_be_gl.h (exact name)

Usage: python3 tools/check_shaders.py [--root DIR]   (default: repo root)
Exit: 0 twins identical + hashes/bindings ok; 1 divergence or stale blob or
      binding drift (with a line-level diff); 2 internal/parse error.
"""
import argparse
import difflib
import hashlib
import os
import re
import sys

# ------------------------------------------------------------- extraction ---
_DECL = re.compile(r'static\s+const\s+char\s*\*\s*(ng_sh_\w+)\s*=')
_LIT = re.compile(r'"(?:[^"\\\n]|\\.)*"')

def fail(msg, code=2):
    print("FAIL: " + msg)
    sys.exit(code)

def extract_shaders(path, expect):
    """variable name -> shader source: the C string literals out of a header
    (every escape in there is Python-compatible, same trick as gen_dxbc.py)."""
    src = open(path, "r", encoding="utf-8").read()
    out = {}
    for m in _DECL.finditer(src):
        name, run, p = m.group(1), [], m.end()
        while p < len(src):
            lm = _LIT.match(src, p)
            if lm:
                run.append(lm.group(0))
                p = lm.end()
                continue
            ch = src[p]
            if ch == ";":
                break
            if not ch.isspace():
                fail("unparsed text between literals of %s in %s" % (name, path))
            p += 1
        if not run:
            fail("no string literals for %s in %s" % (name, path))
        out[name] = "".join(eval(l) for l in run)  # C escapes == Python escapes here
    missing = [n for n in expect if n not in out]
    extra = [n for n in out if n not in expect]
    if missing or extra:
        fail("%s: expected shaders %s, found %s" % (path, sorted(expect), sorted(out)))
    return out

# --------------------------------------------------------------- tokenize ---
_TOKRE = re.compile(
    r"0[xX][0-9a-fA-F]+[uU]?"          # hex literal
    r"|\d+\.\d*[uUfF]?"                # float literal
    r"|\d+[uUfF]?"                     # int literal
    r"|[A-Za-z_]\w*"                   # identifier
    r"|>>|<<|<=|>=|==|!=|&&|\|\|"      # two-char operators
    r"|.")                             # punctuation / single-char operator

def tokenize(line):
    toks, i = [], 0
    while i < len(line):
        if line[i].isspace():
            i += 1
            continue
        m = _TOKRE.match(line, i)
        if not m:
            fail("cannot tokenize %r at offset %d" % (line, i))
        toks.append(m.group(0))
        i = m.end()
    return toks

def strip_comments(src):
    """Remove /* */ and // comments, preserving line structure (provenance)."""
    out, i, n = [], 0, len(src)
    while i < n:
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            if j < 0:
                fail("unterminated block comment")
            out.extend("\n" if c == "\n" else " " for c in src[i:j + 2])
            i = j + 2
        elif src.startswith("//", i):
            j = src.find("\n", i)
            if j < 0:
                j = n
            out.append("\n")
            i = j
        else:
            out.append(src[i])
            i += 1
    return "".join(out)

# ------------------------------------------------------------ dialect map ---
TYPEMAP = {"vec2": "float2", "vec3": "float3", "vec4": "float4",
           "ivec2": "int2", "ivec3": "int3", "ivec4": "int4",
           "uvec2": "uint2", "uvec3": "uint3", "uvec4": "uint4",
           "bvec2": "bool2", "bvec3": "bool3", "bvec4": "bool4"}
CB_TYPES = {"float", "float2", "float3", "float4", "int", "int2", "int3",
            "int4", "uint", "uint2", "uint3", "uint4", "bool", "bool2"}
CASTS = {"float", "int", "uint", "bool", "half", "double"}
# GL attribute/varying name -> the HLSL name the backend feeds it (decl context)
DECLMAP = {"aPos": "pos", "aUV": "uv", "aColor": "color",
           "vColor": "color", "vUV": "uv", "vPix": "pix"}
# GL attribute/varying name -> tokens as the HLSL stage accesses them (body)
GL_BODY = {
    "main_vs": {"aPos": ["i", ".", "pos"], "aUV": ["i", ".", "uv"],
                "aColor": ["i", ".", "color"], "vColor": ["o", ".", "color"],
                "vUV": ["o", ".", "uv"], "gl_Position": ["o", ".", "pos"],
                "mix": ["lerp"]},
    "main_fs": {"vColor": ["i", ".", "color"], "vUV": ["i", ".", "uv"],
                "mix": ["lerp"]},
    "round_vs": {"aPos": ["pos"], "vPix": ["o", ".", "pix"],
                 "gl_Position": ["o", ".", "pos"], "mix": ["lerp"]},
    "round_fs": {"vPix": ["i", ".", "pix"], "mix": ["lerp"]},
}
# struct field role per (pair, struct name): which GL declaration kind it twins
STRUCT_ROLE = {("main_vs", "VSIn"): "IN", ("main_vs", "PSIn"): "OUT",
               ("main_fs", "PSIn"): "IN",
               ("round_vs", "VSOut"): "OUT", ("round_fs", "VSOut"): "IN"}
BUCKET_ORDER = ("IN", "UNI", "TEX", "OUT")

# ------------------------------------------------------------ token tools ---
def match_paren(toks, i, open_t="(", close_t=")"):
    """toks[i] is open_t; return (tokens inside, index of the matching close)."""
    depth, j = 0, i
    while j < len(toks):
        if toks[j] == open_t:
            depth += 1
        elif toks[j] == close_t:
            depth -= 1
            if depth == 0:
                return toks[i + 1:j], j
        j += 1
    fail("unbalanced %s at token %d" % (open_t, i))

def split_top(toks, sep=","):
    """Split a token list on top-level separators -> list of token lists."""
    args, depth, cur = [], 0, []
    for t in toks:
        if t in "([":
            depth += 1
        elif t in ")]":
            depth -= 1
        if t == sep and depth == 0:
            args.append(cur)
            cur = []
        else:
            cur.append(t)
    args.append(cur)
    return args

def replace_seq(toks, pat, rep):
    out, i, k = [], 0, 0
    while i < len(toks):
        if toks[i:i + len(pat)] == pat:
            out.extend(rep)
            i += len(pat)
        else:
            out.append(toks[i])
            i += 1
    return out

def unwrap1(toks):
    """Drop one layer of surrounding parens if the list is exactly one group."""
    if len(toks) >= 2 and toks[0] == "(" :
        _, end = match_paren(toks, 0)
        if end == len(toks) - 1:
            return toks[1:-1]
    return toks

def normalize_casts(toks):
    """Canonical cast spelling: '( cast ) ( arg )', arg normalized recursively.
    GL's float(E)/uint(E) and HLSL's (float)(E)/(uint)E all converge here;
    the cast type set is exact, so float2(...)/int2(...) constructors pass."""
    out, i = [], 0
    while i < len(toks):
        t = toks[i]
        # C style: ( float ) ...
        if (t == "(" and i + 2 < len(toks) and toks[i + 1] in CASTS
                and toks[i + 2] == ")"):
            cast, j = toks[i + 1], i + 3
            if j < len(toks) and toks[j] == "(":
                arg, j2 = match_paren(toks, j)
                i = j2 + 1
            else:  # bare member/call chain: (uint)gp.x -> arg gp . x
                arg, i = collect_chain(toks, j)
            out += ["(", cast, ")", "(", *normalize_casts(unwrap1(arg)), ")"]
            continue
        # function style: float ( ... )
        if t in CASTS and i + 1 < len(toks) and toks[i + 1] == "(":
            arg, end = match_paren(toks, i + 1)
            i = end + 1
            out += ["(", t, ")", "(", *normalize_casts(unwrap1(arg)), ")"]
            continue
        out.append(t)
        i += 1
    return out

def collect_chain(toks, j):
    """A C-style cast's bare argument: ident . ident / [ ... ] / ( ... ) chain."""
    if j >= len(toks):
        fail("cast with no argument")
    out, j = [toks[j]], j + 1
    while j < len(toks):
        if toks[j] == "." and j + 1 < len(toks):
            out += [toks[j], toks[j + 1]]
            j += 2
        elif toks[j] == "[":
            grp, k = match_paren(toks, j, "[", "]")
            out += ["[", *grp, "]"]
            j = k + 1
        elif toks[j] == "(":
            grp, k = match_paren(toks, j)
            out += ["(", *grp, ")"]
            j = k + 1
        else:
            break
    return out, j

def normalize_calls(toks):
    """texture()/Sample() -> SAMPLE(tex, coord); texelFetch()/Load() ->
    TEXLOAD(tex, coord, lod). Argument lists must match their registered
    arity or the rule declines and the diff catches the divergence."""
    out, i = [], 0
    while i < len(toks):
        t = toks[i]
        # GL free function: texture ( A , B )
        if t == "texture" and toks[i + 1:i + 2] == ["("]:
            args, end = split_args(toks, i + 1)
            if len(args) == 2:
                out += ["SAMPLE", "(", *args[0], ",", *args[1], ")"]
                i = end + 1
                continue
        # HLSL method on a texture: NAME . Sample ( sampler , coord )
        if (t not in (".", ",", "(", ")") and toks[i + 1:i + 2] == ["."]
                and toks[i + 2:i + 3] == ["Sample"] and toks[i + 3:i + 4] == ["("]):
            args, end = split_args(toks, i + 3)
            if len(args) == 2:  # the SamplerState has no GLSL 330 counterpart
                out += ["SAMPLE", "(", t, ",", *args[1], ")"]
                i = end + 1
                continue
        # GL free function: texelFetch ( tex , coord , lod )
        if t == "texelFetch" and toks[i + 1:i + 2] == ["("]:
            args, end = split_args(toks, i + 1)
            if len(args) == 3:
                out += ["TEXLOAD", "(", *args[0], ",", *args[1], ",", *args[2], ")"]
                i = end + 1
                continue
        # HLSL method: NAME . Load ( int3 ( coord , lod ) )
        if (t not in (".", ",", "(", ")") and toks[i + 1:i + 2] == ["."]
                and toks[i + 2:i + 3] == ["Load"] and toks[i + 3:i + 4] == ["("]
                and toks[i + 4:i + 5] == ["int3"] and toks[i + 5:i + 6] == ["("]):
            args, end = split_args(toks, i + 5)
            if len(args) == 2 and toks[end + 1:end + 2] == [")"]:
                out += ["TEXLOAD", "(", t, ",", *args[0], ",", *args[1], ")"]
                i = end + 2
                continue
        out.append(t)
        i += 1
    return out

def split_args(toks, i):
    """toks[i] == '('; return (list of argument token lists, index of ')')."""
    inner, end = match_paren(toks, i)
    return split_top(inner), end

def is_float_suffix(tok):
    return re.fullmatch(r"\d+\.?\d*[fF]", tok) is not None

# ------------------------------------------------- per-line structural rules -
# A rule returns None (no match), or a list of emissions:
#   ("drop",)                    the line is registered plumbing, gone
#   ("decl", bucket, toks)      a declaration, bucketed, already canonical
#   ("code", toks)              a code line, still needing common normalization
#   ("codefinal", toks)         a code line that is already canonical

def gl_rule(toks, pair, ctx):
    # #version 330 core - GL-only plumbing
    if toks[:2] == ["#", "version"]:
        return [("drop",)]
    # layout(location=N) in TYPE aName;
    if (toks[0] == "layout" and len(toks) == 10 and toks[-1] == ";"
            and toks[1] == "(" and toks[2] == "location" and toks[4] != ")"
            and toks[5] == ")" and toks[6] == "in"):
        return [("decl", "IN", ["DECL_IN", TYPEMAP.get(toks[7], toks[7]),
                                DECLMAP.get(toks[8], toks[8])])]
    # the render target declaration (HLSL spells it ': SV_Target' on main)
    if toks == ["out", "vec4", "frag", ";"]:
        return [("drop",)]
    # uMode is a uniform here and the NG_MODE compile-time define there; the
    # branch chain below carries the mapping (main_fs only). It stays in the
    # GL uniform set - the backend binds it like any other.
    if toks == ["uniform", "int", "uMode", ";"]:
        ctx["extras"].append(toks[2])
        return [("drop",)]
    # uniform sampler2D NAME;  <->  Texture2D NAME : register(tN);
    if toks[0] == "uniform" and len(toks) == 4 and toks[-1] == ";":
        if toks[1] == "sampler2D":
            return [("decl", "TEX", ["DECL_TEX", toks[2]])]
        if toks[1] in CB_TYPES or TYPEMAP.get(toks[1], toks[1]) in CB_TYPES:
            return [("decl", "UNI", ["DECL_UNI", TYPEMAP.get(toks[1], toks[1]),
                                     toks[2]])]
    # in TYPE name; / out TYPE name;
    if toks[0] in ("in", "out") and len(toks) == 4 and toks[-1] == ";":
        bucket = "IN" if toks[0] == "in" else "OUT"
        return [("decl", bucket,
                 ["DECL_" + bucket, TYPEMAP.get(toks[1], toks[1]),
                  DECLMAP.get(toks[2], toks[2])])]
    # void main(){  <->  the HLSL main signatures (return type + semantics)
    if toks == ["void", "main", "(", ")", "{"]:
        return [("codefinal", ["MAIN"])]
    # the uMode branch chain (main_fs only): if/else-if/else with inline body
    if pair == "main_fs" and len(toks) >= 5 and toks[-1] == ";":
        if (toks[0] == "if" and len(toks) >= 9 and toks[-1] == ";"
                and toks[1:4] == ["(", "uMode", "=="] and toks[6:8] == ["frag", "="]):
            return [("codefinal", ["BRANCH", "MODE", toks[4]]),
                    ("code", ["RET", *toks[8:-1]])]
        if (toks[:3] == ["else", "if", "("] and len(toks) >= 10
                and toks[3:5] == ["uMode", "=="] and toks[7:9] == ["frag", "="]):
            return [("codefinal", ["BRANCH", "ELIF", toks[5]]),
                    ("code", ["RET", *toks[9:-1]])]
        if toks[0] == "else" and toks[1:3] == ["frag", "="]:
            return [("codefinal", ["BRANCH", "ELSE"]),
                    ("code", ["RET", *toks[3:-1]])]
    # frag = BODY;  <->  return BODY;
    if toks[0] == "frag" and toks[1:2] == ["="] and toks[-1] == ";":
        return [("code", ["RET", *toks[2:-1]])]
    if toks[0] == "return" and toks[-1] == ";":
        return [("code", ["RET", *toks[1:-1]])]
    return None

def hl_rule(toks, pair, ctx):
    # cbuffer NGMain : register(b0) {  ...  };
    if toks[0] == "cbuffer" and toks[-1] == "{":
        ctx["cb"] += 1
        return [("drop",)]
    if toks == ["}", ";"]:
        if ctx["cb"] > 0:
            ctx["cb"] -= 1
            return [("drop",)]
        return None
    # a cbuffer field: float2 uRes;
    if ctx["cb"] > 0 and len(toks) == 3 and toks[-1] == ";" and toks[0] in CB_TYPES:
        return [("decl", "UNI", ["DECL_UNI", toks[0], toks[1]])]
    # one-line structs: inputs, outputs, SV_Position plumbing
    # shape: struct NAME { T f : SEM; ... };  -> inside drops the last field's ';'
    if toks[0] == "struct" and toks[-2:] == ["}", ";"] and toks[-3] == ";":
        role = STRUCT_ROLE.get((pair, toks[1]))
        if role is None:
            fail("struct %s in pair %s has no registered role" % (toks[1], pair))
        inside = toks[3:-3]
        out = []
        for fld in split_top(inside, ";"):
            if len(fld) != 4 or fld[2] != ":":
                fail("malformed struct field %r in %s" % (fld, toks[1]))
            if fld[3] == "SV_POSITION":
                continue  # the position rides SV_Position, mapped via o.pos
            out.append(("decl", role, ["DECL_" + role,
                                       TYPEMAP.get(fld[0], fld[0]), fld[1]]))
        return out or [("drop",)]
    # Texture2D uTex : register(t0);  <->  uniform sampler2D uTex;
    if toks[0] == "Texture2D" and len(toks) >= 4 and toks[-1] == ";" and toks[2] == ":":
        return [("decl", "TEX", ["DECL_TEX", toks[1]])]
    # SamplerState uSamp : register(s0); - no GLSL 330 counterpart, bound here
    if toks[0] == "SamplerState" and toks[-1] == ";":
        return [("drop",)]
    # main signatures
    if (toks[1:2] == ["main"] and toks[-1] == "{"
            and toks[0] in ("PSIn", "VSOut", "float4")):
        out = []
        if "POSITION" in toks:  # round_vs takes the attribute as a parameter
            k = toks.index("POSITION")
            if k < 3 or toks[k - 3:k] != ["float2", toks[k - 2], ":"]:
                fail("malformed POSITION parameter in %s main" % pair)
            out.append(("decl", "IN", ["DECL_IN", "float2", toks[k - 2]]))
        out.append(("codefinal", ["MAIN"]))
        return out
    # output-struct plumbing: 'PSIn o;' / 'return o;'
    if toks in (["PSIn", "o", ";"], ["VSOut", "o", ";"]):
        return [("drop",)]
    if toks == ["return", "o", ";"]:
        return [("drop",)]
    # the NG_MODE preprocessor chain (main_fs only)
    if toks[0] == "#":
        if pair != "main_fs":
            return None
        if toks[1:4] == ["if", "NG_MODE", "=="]:
            return [("codefinal", ["BRANCH", "MODE", toks[4]])]
        if toks[1:4] == ["elif", "NG_MODE", "=="]:
            return [("codefinal", ["BRANCH", "ELIF", toks[4]])]
        if toks[1:2] == ["else"]:
            return [("codefinal", ["BRANCH", "ELSE"])]
        if toks[1:2] == ["endif"]:
            return [("drop",)]
        return None
    # return BODY;
    if toks[0] == "return" and toks[-1] == ";":
        return [("code", ["RET", *toks[1:-1]])]
    return None

# ------------------------------------------------------- normalization pass --
def common_norm(toks, side, pair):
    toks = [TYPEMAP.get(t, t) for t in toks]
    toks = [t[:-1] if is_float_suffix(t) else t for t in toks]  # 0.22f -> 0.22
    if side == "gl":
        # the ONE sanctioned semantic difference, part 1: gl_FragCoord is
        # y-up and the snapshot carries the target's own orientation, i.pix
        # is y-down and the snapshot carries the target's orientation - both
        # sample the fragment's own pixel. Registered, round_fs only.
        if pair == "round_fs":
            toks = replace_seq(toks, ["gl_FragCoord", ".", "xy"], ["i", ".", "pix"])
        bmap = GL_BODY[pair]
        out = []
        for t in toks:
            out.extend(bmap.get(t, [t]))
        toks = out
    toks = normalize_casts(toks)
    toks = normalize_calls(toks)
    return toks

def normalize_source(src, side, pair, fname):
    """shader source -> (canonical lines [(lineno, text)], uniforms set)."""
    decls = {b: [] for b in BUCKET_ORDER}
    code, uniforms = [], set()
    ctx = {"cb": 0, "extras": []}
    rule = gl_rule if side == "gl" else hl_rule
    src = strip_comments(src)
    for lineno, line in enumerate(src.splitlines(), 1):
        toks = tokenize(line)
        if not toks:
            continue
        emissions = rule(toks, pair, ctx)
        if emissions is None:
            emissions = [("code", toks)]
        for em in emissions:
            kind = em[0]
            if kind == "drop":
                continue
            if kind == "decl":
                bucket, dtoks = em[1], em[2]
                decls[bucket].append((lineno, join_toks(dtoks)))
                if dtoks[0] in ("DECL_UNI", "DECL_TEX"):
                    uniforms.add(dtoks[-1])
            else:
                ctoks = em[1]
                if kind == "code":
                    ctoks = common_norm(ctoks, side, pair)
                code.append((lineno, join_toks(ctoks)))
    if ctx["cb"] != 0:
        fail("%s: unbalanced cbuffer braces" % fname)
    uniforms |= set(ctx["extras"])
    lines = []
    for b in BUCKET_ORDER:
        lines.extend(decls[b])
    lines.extend(code)
    return lines, uniforms

def join_toks(toks):
    s = ""
    for k, t in enumerate(toks):
        if not s:
            s = t
        elif t in (",", ";", ")", "]", ".") or toks[k - 1] in ("(", "[", "."):
            s += t
        else:
            s += " " + t
    return s

def render_diff(gl_lines, hl_lines):
    """Line-level diff of the two canonical streams. The compared text is the
    normalized token stream; the source line numbers ride along as provenance
    so the failure points at the exact shader line on both sides."""
    sm = difflib.SequenceMatcher(None, [t for _, t in gl_lines],
                                 [t for _, t in hl_lines], autojunk=False)
    out = []
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == "equal":
            continue
        out.append("  @@ %s: GL lines %d-%d vs HLSL lines %d-%d @@"
                   % (tag, i1 + 1, i2, j1 + 1, j2))
        for k in range(i1, i2):
            out.append("    GL   %4d | %s" % (gl_lines[k][0], gl_lines[k][1]))
        for k in range(j1, j2):
            out.append("  - HLSL %4d | %s" % (hl_lines[k][0], hl_lines[k][1]))
    return "\n".join(out)

# ------------------------------------------------------------ leftover guards -
GL_FORBIDDEN = {"#", "layout", "gl_FragCoord", "uMode"}
HL_FORBIDDEN = {"#", "register", "NG_MODE"}

def check_leftovers(lines, side, pair, fname):
    bad = GL_FORBIDDEN if side == "gl" else HL_FORBIDDEN
    for lineno, text in lines:
        for tok in tokenize(text):
            if tok in bad:
                fail("%s: %s line %d keeps unregistered token %r - the twin "
                     "divergence is not covered by a registered mapping"
                     % (fname, pair, lineno, tok))

# ------------------------------------------------------ binding / sha checks -
def word_in(text, w):
    return re.search(r"\b" + re.escape(w) + r"\b", text) is not None

def c_alias(name):
    """uRect -> rect, uRes -> res, uFillTop -> fillTop (the backend's cb
    field spelling); the HLSL backend pushes via cb fields, not GL names."""
    if name.startswith("u") and len(name) > 1:
        return name[1:][0].lower() + name[1:][1:]
    return None

def check_uniforms(names, backend, fname, allow_alias):
    missing = []
    for n in sorted(names):
        if word_in(backend, n):
            continue
        if allow_alias:
            a = c_alias(n)
            if a and word_in(backend, a):
                continue
        missing.append(n)
    return missing

# ---------------------------------------------------------------------- main --
def main():
    ap = argparse.ArgumentParser(description="GLSL/HLSL structural twin linter")
    default_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--root", default=default_root,
                    help="repo root (default: the checkout this tool lives in)")
    args = ap.parse_args()
    eng = os.path.join(args.root, "libs", "engine")
    gl_path = os.path.join(eng, "ng_shaders.h")
    hl_path = os.path.join(eng, "ng_shaders_dx11.h")
    dxbc_path = os.path.join(eng, "ng_shaders_dxbc.h")
    glbe_path = os.path.join(eng, "ng_gpu_be_gl.h")
    hlbe_path = os.path.join(eng, "ng_gpu_be_dx11.h")
    for p in (gl_path, hl_path, dxbc_path, glbe_path, hlbe_path):
        if not os.path.isfile(p):
            fail("missing %s" % p)

    gl_sh = extract_shaders(gl_path, ["ng_sh_main_vs", "ng_sh_main_fs",
                                      "ng_sh_round_vs", "ng_sh_round_fs"])
    hl_sh = extract_shaders(hl_path, ["ng_sh_dx11_main_vs", "ng_sh_dx11_main_fs",
                                      "ng_sh_dx11_round_vs", "ng_sh_dx11_round_fs"])
    pairs = [("main_vs", "ng_sh_main_vs", "ng_sh_dx11_main_vs"),
             ("main_fs", "ng_sh_main_fs", "ng_sh_dx11_main_fs"),
             ("round_vs", "ng_sh_round_vs", "ng_sh_dx11_round_vs"),
             ("round_fs", "ng_sh_round_fs", "ng_sh_dx11_round_fs")]

    failures, gl_uniforms, hl_uniforms = [], set(), set()
    for pair, gvar, hvar in pairs:
        gl_lines, gU = normalize_source(gl_sh[gvar], "gl", pair, gvar)
        hl_lines, hU = normalize_source(hl_sh[hvar], "hl", pair, hvar)
        gl_uniforms |= gU
        hl_uniforms |= hU
        check_leftovers(gl_lines, "gl", pair, gvar)
        check_leftovers(hl_lines, "hl", pair, hvar)
        if [t for _, t in gl_lines] != [t for _, t in hl_lines]:
            failures.append("shader twins diverge in pair %s:\n%s"
                            % (pair, render_diff(gl_lines, hl_lines)))

    # the embedded blob must be the sha of the current HLSL twin
    dxbc = open(dxbc_path, "r", encoding="utf-8").read()
    m = re.search(r'#define\s+NG_DXBC_SRC_SHA256\s+"([0-9a-fA-F]{64})"', dxbc)
    if not m:
        failures.append("ng_shaders_dxbc.h carries no NG_DXBC_SRC_SHA256")
    else:
        actual = hashlib.sha256(open(hl_path, "rb").read()).hexdigest()
        if m.group(1).lower() != actual:
            failures.append("stale DXBC blob: NG_DXBC_SRC_SHA256 is %s, "
                            "sha256(ng_shaders_dx11.h) is %s - regenerate "
                            "(tools/gen_dxbc.py, or tools/gen_dxbc_local.py)"
                            % (m.group(1), actual))

    # binding drift: shader uniforms must exist in the backends that push them
    hlbe = open(hlbe_path, "r", encoding="utf-8").read()
    glbe = open(glbe_path, "r", encoding="utf-8").read()
    miss_hl = check_uniforms(hl_uniforms, hlbe, "ng_gpu_be_dx11.h", True)
    miss_gl = check_uniforms(gl_uniforms, glbe, "ng_gpu_be_gl.h", False)
    if miss_hl:
        failures.append("HLSL uniforms not bound in ng_gpu_be_dx11.h (exact "
                        "name or cb field alias): %s" % ", ".join(miss_hl))
    if miss_gl:
        failures.append("GL uniforms not bound in ng_gpu_be_gl.h: %s"
                        % ", ".join(miss_gl))

    if failures:
        for f in failures:
            print("FAIL: " + f)
        sys.exit(1)
    print("shaders: GL/HLSL twins token-identical (4 stage pairs, "
          "registered dialect mappings only)")
    print("shaders: DXBC blob fresh - NG_DXBC_SRC_SHA256 matches "
          "ng_shaders_dx11.h (%s)" % m.group(1)[:12])
    print("shaders: uniform bindings ok - %d HLSL uniforms in ng_gpu_be_dx11.h, "
          "%d GL uniforms in ng_gpu_be_gl.h" % (len(hl_uniforms), len(gl_uniforms)))

if __name__ == "__main__":
    main()
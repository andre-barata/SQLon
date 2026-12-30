#!/usr/bin/env python3
"""gen_dxbc_local.py - build libs/engine/ng_shaders_dxbc.h with no VM.

tools/gen_dxbc.py stays the canonical route: it runs the VM's own
d3dcompiler_47 over the DX11 shader header. This is the fallback for when
the Windows VM is off and cannot be reached: it compiles the same four
shader sources (three NG_MODE variants of the main fragment shader, two
vertex shaders, one big rounded-rect fragment shader) with the REAL
Microsoft FXC compiler - d3dcompiler_43.dll from the DirectX June 2010
redist - through a tiny loader under wine. wine's built-in d3dcompiler
is a stub that returns empty blobs, so the native DLL is required:

  1) download https://download.microsoft.com/download/8/4/a/84a35bf1-dafe-4ae8-82af-ad2ae20b6b14/directx_Jun2010_redist.exe
  2) carve + unpack the nested cab (cabextract; the outer cab is at
     file offset 28376 of the SFX):
       dd if=directx_Jun2010_redist.exe of=dx.cab bs=1 skip=28376
       cabextract -d outer dx.cab Jun2010_D3DCompiler_43_x64.cab
       cabextract -d fxc outer/Jun2010_D3DCompiler_43_x64.cab
  3) put D3DCompiler_43.dll in the compiler dir below (default
     ~/.cache/dxbc-local, override with --fxc-dir or $FXC_DIR); loader.exe
     is cross-compiled there on first use from tools/d3dcompile_loader.c.

WHY NOT DXC: Microsoft's DXC (NuGet Microsoft.Direct3D.DXC) only emits
Shader Model 6.0 - it "promotes" a ps_4_0 request to SM 6.0 and wraps the
result in a DXIL-in-DXBC container, which a D3D11 device refuses (D3D11
tops out at SM 5.1), so the runtime would silently fall back to D3DCompile
and the blob would buy nothing. FXC d3dcompiler_43 emits genuine SM 4.0
DXBC (RDEF/ISGN/OSGN/SHDR/STAT parts, no DXIL), byte-compared against the
VM route's blobs: signatures and (for every shader except round_fs) the
shader code itself are identical; only round_fs's code and the debug/
resource sections differ - FXC 2010 vs 2025 version drift, user-accepted.

The emitted header keeps gen_dxbc.py's exact container format
(NG_DXBC_SRC_SHA256 + ng_dxbc_* arrays + _len values), so
ng_gpu_be_dx11.h consumes it unchanged. The VM route remains authoritative:
when the VM is next available, regenerate with tools/gen_dxbc.py.

Usage: python3 tools/gen_dxbc_local.py [--out <path>]
Exit: 0 ok, 3 setup/transfer failure, 4 compile failure.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import importlib.util
_spec = importlib.util.spec_from_file_location("gen_dxbc", os.path.join(REPO, "tools", "gen_dxbc.py"))
_gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_gen)          # JOBS + extract_shaders reused verbatim
extract_shaders, JOBS = _gen.extract_shaders, _gen.JOBS

OUT = os.path.join(REPO, "libs", "engine", "ng_shaders_dxbc.h")
DX11_HDR = os.path.join(REPO, "libs", "engine", "ng_shaders_dx11.h")
LOADER_SRC = os.path.join(REPO, "tools", "d3dcompile_loader.c")
DLL_NAME = "d3dcompiler_43.dll"


def fail(msg, code=4):
    print("[gen_dxbc_local] " + msg, file=sys.stderr)
    sys.exit(code)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--fxc-dir", default=os.environ.get("FXC_DIR") or os.path.expanduser("~/.cache/dxbc-local"))
    args = ap.parse_args()
    fxc_dir = os.path.abspath(os.path.expanduser(args.fxc_dir))
    os.makedirs(fxc_dir, exist_ok=True)

    dll = os.path.join(fxc_dir, DLL_NAME)
    if not os.path.exists(dll):
        fail("no %s in %s - see this file's docstring for the June 2010 redist extraction" % (DLL_NAME, fxc_dir), 3)
    loader = os.path.join(fxc_dir, "loader.exe")
    if not os.path.exists(loader):
        gcc = shutil.which("x86_64-w64-mingw32-gcc")
        if not gcc:
            fail("no mingw cross-compiler for tools/d3dcompile_loader.c", 3)
        subprocess.run([gcc, "-O2", "-o", loader, LOADER_SRC, "-static"], check=True)
        print("[gen_dxbc_local] built %s" % loader)

    shaders = extract_shaders()
    src_sha = hashlib.sha256(open(DX11_HDR, "rb").read()).hexdigest()
    work = tempfile.mkdtemp(prefix="dxbc-local-")
    try:
        for name, src in shaders.items():
            open(os.path.join(work, name + ".hlsl"), "w").write(src)
        blobs, meta = {}, []
        for var, out_name, target, defines in JOBS:
            out = out_name + ".cso"
            cmd = ["wine", loader, var + ".hlsl", target, "main", out] + ["%s=%s" % d for d in defines]
            env = dict(os.environ, WINEDEBUG="-all", DXCDLL=DLL_NAME,
                       WINEDLLOVERRIDES="d3dcompiler_43=n")
            r = subprocess.run(cmd, cwd=work, env=env, capture_output=True, text=True, timeout=120)
            if r.returncode != 0 or not os.path.exists(os.path.join(work, out)):
                fail("%s/%s failed: %s" % (var, target, (r.stderr or r.stdout).strip()), 4)
            data = open(os.path.join(work, out), "rb").read()
            if data[:4] != b"DXBC":
                fail("%s/%s: not a DXBC container" % (var, target), 4)
            blobs[out_name] = data
            mode = "NG_MODE=" + defines[0][1] if defines else "no defines"
            meta.append((out_name, var, target, mode, len(data)))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    # same guard as the VM route: the three main-PS modes must differ, or a
    # define never reached the compiler and two render modes would alias
    trio = [blobs["main_ps%d" % i] for i in range(3)]
    if len(set(trio)) != 3:
        fail("main_ps0/1/2 blobs are not all distinct - define propagation broke", 4)

    def rows(data):
        out = []
        for i in range(0, len(data), 16):
            chunk = data[i:i + 16]
            out.append("    " + ",".join("0x%02x" % b for b in chunk) +
                       ("," if i + 16 < len(data) else ""))
        return "\n".join(out)

    now = datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
    lines = [
        "/*",
        "  ng_shaders_dxbc.h : the six D3D11 shaders of ng_shaders_dx11.h,",
        "  precompiled to DXBC so the executables do not need d3dcompiler_47",
        "  at startup (the runtime D3DCompile path in ng_gpu_be_dx11.h is only",
        "  the fallback if a blob is refused). GENERATED FILE - DO NOT EDIT.",
        "",
        "  Regenerate whenever ng_shaders_dx11.h changes. Two routes:",
        "    python3 tools/gen_dxbc.py         VM route, d3dcompiler_47 on",
        "                                      the Windows VM - canonical",
        "                                      bytecode",
        "    python3 tools/gen_dxbc_local.py   local route, FXC",
        "                                      d3dcompiler_43 under wine, no",
        "                                      VM needed; differs from the",
        "                                      VM route (version drift,",
        "                                      user-accepted)",
        "",
        "  Source shader header : libs/engine/ng_shaders_dx11.h",
        "  Source sha256        : %s" % src_sha,
        "  Compiler             : d3dcompiler_43.dll D3DCompile (FXC,",
        "                         DirectX June 2010 redist) under wine;",
        "                         targets vs_4_0 / ps_4_0, entry \"main\"",
        "  Generated            : %s" % now,
        "",
        "  License: zlib/libpng. (c) 2026 André Barata.",
        "*/",
        "#ifndef NG_SHADERS_DXBC_H",
        "#define NG_SHADERS_DXBC_H",
        "",
        '#define NG_DXBC_SRC_SHA256 "%s"' % src_sha,
        "",
    ]
    for out_name, var, target, mode, n in meta:
        lines.append("/* %s (%s) -> %s, %d bytes of DXBC */" % (var, mode, target, n))
        lines.append("static const unsigned char ng_dxbc_%s[] = {" % out_name)
        lines.append(rows(blobs[out_name]))
        lines.append("};")
        lines.append("static const unsigned int ng_dxbc_%s_len = %d;" % (out_name, n))
        lines.append("")
    lines.append("#endif /* NG_SHADERS_DXBC_H */")
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("[gen_dxbc_local] wrote %s (source sha %s)" % (args.out, src_sha[:16]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
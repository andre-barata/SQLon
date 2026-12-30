#!/usr/bin/env python3
"""
tools/gen_dxbc.py - regenerate libs/engine/ng_shaders_dxbc.h: the six
D3D11 shaders of ng_shaders_dx11.h, precompiled to DXBC bytecode on a real
Windows box so the shipped executables do NOT need d3dcompiler_47.dll at
startup (the runtime compile stays as the fallback path in ng_gpu_be_dx11.h).

This stays the canonical route (bytecode from the VM's own d3dcompiler_47).
When the VM is unreachable, tools/gen_dxbc_local.py emits the same container
from the same HLSL using FXC d3dcompiler_43.dll under wine (not DXC: DXC
only emits SM 6.0 DXIL, which a D3D11 device refuses, silently defeating
the blob); its blobs differ from this route's (compiler version drift,
user-accepted) - come back here when the VM is next available.

Why a VM round trip: the Linux build box has no fxc/dxc, and the shader
targets (vs_4_0/ps_4_0) must be produced by the same D3DCompile that the
runtime fallback uses - d3dcompiler_47.dll ships with every Windows since 8,
so the script P/Invokes D3DCompile from PowerShell on the Windows VM (the
same SSH transport tools/winsmoke.py uses).

Re-running it (whenever ng_shaders_dx11.h changes):

  source ~/.bashrc          # WINVM_HOST / WINVM_USER / WINVM_PASSWORD
  python3 tools/gen_dxbc.py

The tool embeds the SHA-256 of ng_shaders_dx11.h in the generated header
(NG_DXBC_SRC_SHA256 and a comment) so a stale blob file is visibly stale;
after regenerating, run the normal gates (make test / winsmoke verify) and
commit ng_shaders_dx11.h and ng_shaders_dxbc.h together.

Credentials come from the environment only (WINVM_PASSWORD et al), same
contract as winsmoke.py; nothing secret is written to disk or argv.

Exit: 0 ok, 3 setup/transfer failure, 4 compile failure on the VM.
"""
import argparse
import datetime
import hashlib
import importlib.util
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHADER_H = os.path.join(REPO, "libs", "engine", "ng_shaders_dx11.h")
OUT_H = os.path.join(REPO, "libs", "engine", "ng_shaders_dxbc.h")
REMOTE = r"C:\SQLon-dxbc"

# the six shaders: (variable in ng_shaders_dx11.h, output name, target, defines)
JOBS = [
    ("ng_sh_dx11_main_vs",  "main_vs",  "vs_4_0", []),
    ("ng_sh_dx11_main_fs",  "main_ps0", "ps_4_0", [("NG_MODE", "0")]),
    ("ng_sh_dx11_main_fs",  "main_ps1", "ps_4_0", [("NG_MODE", "1")]),
    ("ng_sh_dx11_main_fs",  "main_ps2", "ps_4_0", [("NG_MODE", "2")]),
    ("ng_sh_dx11_round_vs", "round_vs", "vs_4_0", []),
    ("ng_sh_dx11_round_fs", "round_fs", "ps_4_0", []),
]

def log(msg):
    print(msg, flush=True)

def fail(msg, code):
    log("FAIL: " + msg)
    sys.exit(code)

# --------------------------------------------------------------- extract ---
_LITERAL = re.compile(r'"(?:[^"\\\n]|\\.)*"')
_DECL = re.compile(r'static\s+const\s+char\s*\*\s*(ng_sh_dx11_\w+)\s*=')

def extract_shaders():
    """variable name -> HLSL source: the C string literals out of
    ng_shaders_dx11.h (every escape in there is Python-compatible)."""
    src = open(SHADER_H, "r", encoding="utf-8").read()
    out = {}
    for m in _DECL.finditer(src):
        name, run, p = m.group(1), [], m.end()
        while p < len(src):
            lm = _LITERAL.match(src, p)
            if lm:
                run.append(lm.group(0))
                p = lm.end()
                continue
            ch = src[p]
            if ch == ";":
                break
            if not ch.isspace():
                fail("unparsed text between literals of %s" % name, 3)
            p += 1
        if not run:
            fail("no string literals for %s" % name, 3)
        out[name] = "".join(eval(l) for l in run)  # C escapes == Python escapes here
    if len(out) != 4:   # main_vs, main_fs, round_vs, round_fs (main_fs compiles x3)
        fail("expected 4 shader variables in ng_shaders_dx11.h, found %d" % len(out), 3)
    return out

# ------------------------------------------------------------ VM plumbing ---
# One PowerShell script: P/Invoke D3DCompile out of d3dcompiler_47.dll for
# each job, write the blob base64 to <name>.b64 and its size to <name>.size.
PS_SCRIPT = r"""
$ErrorActionPreference = "Stop"
$dir = "__DIR__"
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class NgD3D {
    [StructLayout(LayoutKind.Sequential)]
    public struct ShaderMacro {
        [MarshalAs(UnmanagedType.LPStr)] public string Name;
        [MarshalAs(UnmanagedType.LPStr)] public string Definition;
    }
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate IntPtr GetBufferPointer(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate uint GetBufferSize(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate uint Release(IntPtr self);
    [DllImport("d3dcompiler_47.dll")]
    public static extern int D3DCompile(byte[] pData, UIntPtr dataSize,
        [MarshalAs(UnmanagedType.LPStr)] string sourceName, ShaderMacro[] defines,
        IntPtr include, [MarshalAs(UnmanagedType.LPStr)] string entry,
        [MarshalAs(UnmanagedType.LPStr)] string target, uint flags1, uint flags2,
        out IntPtr code, out IntPtr err);
    // ID3DBlob vtable: IUnknown {QI=0, AddRef=1, Release=2},
    //                    ID3D10Blob {GetBufferPointer=3, GetBufferSize=4}
    public static IntPtr BlobPtr(IntPtr blob) {
        IntPtr vt = Marshal.ReadIntPtr(blob);
        GetBufferPointer fn = (GetBufferPointer)Marshal.GetDelegateForFunctionPointer(
            Marshal.ReadIntPtr(vt, 3 * IntPtr.Size), typeof(GetBufferPointer));
        return fn(blob);
    }
    public static uint BlobSize(IntPtr blob) {
        IntPtr vt = Marshal.ReadIntPtr(blob);
        GetBufferSize fn = (GetBufferSize)Marshal.GetDelegateForFunctionPointer(
            Marshal.ReadIntPtr(vt, 4 * IntPtr.Size), typeof(GetBufferSize));
        return fn(blob);
    }
    public static void BlobRelease(IntPtr blob) {
        if (blob == IntPtr.Zero) return;
        IntPtr vt = Marshal.ReadIntPtr(blob);
        Release fn = (Release)Marshal.GetDelegateForFunctionPointer(
            Marshal.ReadIntPtr(vt, 2 * IntPtr.Size), typeof(Release));
        fn(blob);
    }
}
"@
$jobs = @(
__JOBS__
)
foreach ($job in $jobs) {
    $srcFile = Join-Path $dir ($job.src + ".hlsl")
    $b = [System.IO.File]::ReadAllBytes($srcFile)
    # D3D_SHADER_MACRO arrays are NULL-terminated: one extra null entry
    $n = @($job.defines).Count
    $macros = New-Object 'NgD3D+ShaderMacro[]' ($n + 1)
    for ($i = 0; $i -lt $n; $i++) {
        # assign a whole struct: $macros[$i].Name = ... would mutate a boxed
        # copy and leave the array NULL-terminated at entry 0 (silent, and
        # D3DCompile then compiles with NO defines)
        $m = New-Object 'NgD3D+ShaderMacro'
        $m.Name = $job.defines[$i][0]
        $m.Definition = $job.defines[$i][1]
        $macros[$i] = $m
    }
    $code = [IntPtr]::Zero; $err = [IntPtr]::Zero
    $hr = [NgD3D]::D3DCompile($b, [UIntPtr]::new($b.Length), $null, $macros, [IntPtr]::Zero,
                              "main", $job.target, 0, 0, [ref]$code, [ref]$err)
    if ($hr -lt 0) {
        Write-Error ("compile failed for $($job.name): HRESULT $hr")
        exit 4
    }
    $size = [int][NgD3D]::BlobSize($code)
    $bytes = New-Object byte[] $size
    [System.Runtime.InteropServices.Marshal]::Copy([NgD3D]::BlobPtr($code), $bytes, 0, $size)
    [System.IO.File]::WriteAllBytes((Join-Path $dir ($job.name + ".b64")),
        [System.Convert]::FromBase64String([System.Convert]::ToBase64String($bytes)))
    [NgD3D]::BlobRelease($code)
    [NgD3D]::BlobRelease($err)
    Write-Output ("OK " + $job.name + " " + $size)
}
"""

def jobs_ps():
    """One PS job object per shader. defines is a jagged array of (name, value)
    pairs; the leading comma keeps a single pair from collapsing to two
    scalars (JOBS today carries at most one define each)."""
    items = []
    for var, name, target, defines in JOBS:
        if defines:
            defs = ", " + ", ".join('@("%s","%s")' % d for d in defines)
        else:
            defs = "@()"
        items.append('    (New-Object PSObject -Property @{ src = "%s"; name = "%s"; '
                     'target = "%s"; defines = %s })' % (var, name, target, defs))
    return ",\n".join(items)

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", default=os.environ.get("WINVM_HOST"))
    ap.add_argument("--user", default=os.environ.get("WINVM_USER", "Administrator"))
    ap.add_argument("--password", default=os.environ.get("WINVM_PASSWORD"))
    ap.add_argument("--transport", default=os.environ.get("WINVM_TRANSPORT", "auto"),
                    choices=["auto", "paramiko", "sshpass"])
    args = ap.parse_args()
    if not args.host:
        fail("no host - --host or WINVM_HOST", 3)
    if not args.password:
        fail("no password - --password or WINVM_PASSWORD (never hardcode it)", 3)

    shaders = extract_shaders()
    src_sha = hashlib.sha256(open(SHADER_H, "rb").read()).hexdigest()
    log("ng_shaders_dx11.h sha256 %s" % src_sha)

    # reuse winsmoke.py's Transport (same credential/host contract)
    spec = importlib.util.spec_from_file_location(
        "winsmoke", os.path.join(REPO, "tools", "winsmoke.py"))
    ws = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ws)
    t = ws.make_transport(args.transport, args.host, args.user, args.password)
    try:
        t.connect()
    except Exception as ex:
        fail(str(ex), 3)

    R = REMOTE.replace("/", "\\")
    Rf = REMOTE.replace("\\", "/")
    try:
        try:
            t.rmtree(Rf)
        except Exception:
            pass
        t.mkdir(Rf)
        for var in shaders:
            t.write(Rf + "/" + var + ".hlsl", shaders[var].encode("utf-8"))
        ps = PS_SCRIPT.replace("__DIR__", R).replace("__JOBS__", jobs_ps())
        t.write(Rf + "/compile.ps1", ps.encode("utf-8"))
        rc, out, err = t.run(
            'powershell -NoProfile -ExecutionPolicy Bypass -File "%s\\compile.ps1"' % R, 120)
        if rc is None:
            fail("VM compile timed out", 4)
        text = out.decode("utf-8", "replace").strip()
        if text:
            log(text)
        if rc != 0:
            fail("VM compile failed (rc=%s): %s" %
                 (rc, err.decode("utf-8", "replace").strip()[:500]), 4)
        # fetch the blobs
        blobs = {}
        for _, name, _, _ in JOBS:
            local = os.path.join(REPO, "build", name + ".b64")
            os.makedirs(os.path.dirname(local), exist_ok=True)
            t.get(Rf + "/" + name + ".b64", local)
            blobs[name] = open(local, "rb").read()
            if not blobs[name]:
                fail("empty blob for %s" % name, 4)
        # the three NG_MODE variants MUST differ: identical ones mean the
        # defines never reached D3DCompile (a PS struct-array marshalling
        # bug did exactly this once - all three compiled as mode 0)
        if blobs["main_ps0"] == blobs["main_ps1"] or blobs["main_ps1"] == blobs["main_ps2"]:
            fail("main_ps0/1/2 came back identical - the NG_MODE defines did "
                 "not reach D3DCompile; refusing to write the header", 4)
    finally:
        t.close()

    # ---- write the header --------------------------------------------------
    lines = [
        "/*",
        "  ng_shaders_dxbc.h : the six D3D11 shaders of ng_shaders_dx11.h,",
        "  precompiled to DXBC so the executables do not need d3dcompiler_47",
        "  at startup (the runtime D3DCompile path in ng_gpu_be_dx11.h is only",
        "  the fallback if a blob is refused). GENERATED FILE - DO NOT EDIT.",
        "  Regenerate whenever ng_shaders_dx11.h changes (needs the Windows VM):",
        "",
        "    python3 tools/gen_dxbc.py",
        "",
        "  Source shader header : libs/engine/ng_shaders_dx11.h",
        "  Source sha256        : %s" % src_sha,
        "  Compiler             : d3dcompiler_47.dll D3DCompile (vs_4_0 / ps_4_0,",
        "                         entry \"main\", same call the fallback makes)",
        "  Generated            : %s" % datetime.date.today().isoformat(),
        "",
        "  License: zlib/libpng. (c) 2026 André Barata.",
        "*/",
        "#ifndef NG_SHADERS_DXBC_H",
        "#define NG_SHADERS_DXBC_H",
        "",
        '#define NG_DXBC_SRC_SHA256 "%s"' % src_sha,
        "",
    ]
    for var, name, target, defines in JOBS:
        data = blobs[name]
        mode = "NG_MODE=" + defines[0][1] if defines else "no defines"
        lines.append("/* %s (%s) -> %s, %d bytes of DXBC */" % (var, mode, target, len(data)))
        lines.append("static const unsigned char ng_dxbc_%s[] = {" % name)
        for i in range(0, len(data), 16):
            chunk = data[i:i + 16]
            lines.append("    " + ",".join("0x%02x" % b for b in chunk) +
                         ("," if i + 16 < len(data) else ""))
        lines.append("};")
        lines.append("static const unsigned int ng_dxbc_%s_len = %d;" % (name, len(data)))
        lines.append("")
    lines.append("#endif /* NG_SHADERS_DXBC_H */")
    with open(OUT_H, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    log("wrote %s (%d shaders, source sha256 %s)" %
        (os.path.relpath(OUT_H, REPO), len(JOBS), src_sha[:12]))

if __name__ == "__main__":
    main()
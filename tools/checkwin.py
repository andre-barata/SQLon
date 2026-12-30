#!/usr/bin/env python3
"""checkwin.py - assert what a Windows build is supposed to contain, without Windows.

Cross compiling gets you an .exe, not the .exe you asked for: windres drops a
resource entry whose ID is not numeric, a `system` instead of `per-monitor-aware`
manifest renders blurry on a scaled display, a stray libgcc_dll link turns "one
file" into "a redistributable you forgot to ship", and the icon can be the wrong
picture. All invisible from Linux, which is where they would be introduced - so
the build reads the PE back.

    python3 tools/checkwin.py build/win-x64/sqlon.exe res/icon16.png res/sqlon.ico
    python3 tools/checkwin.py --selftest build/win-x64/sqlon.exe ...

The selftest corrupts a copy in memory and requires the matching checks to go red:
a guard that has never failed is decoration.
"""
import struct
import sys

RT_ICON, RT_GROUP_ICON, RT_VERSION, RT_MANIFEST = 3, 14, 16, 24

# The DLLs a statically linked console may import. Anything else is a dependency
# the user has to install: libgcc_s-*.dll, winpthread, vcruntime140.dll.
ALLOWED_IMPORTS = {
    "kernel32.dll", "user32.dll", "gdi32.dll", "opengl32.dll", "advapi32.dll",
    "shell32.dll", "ole32.dll", "comdlg32.dll", "ws2_32.dll", "winmm.dll",
    "comctl32.dll", "shcore.dll", "ntdll.dll", "msvcrt.dll", "winspool.drv",
    # the D3D11 default Windows build (SQLO_GPU_GL=1 keeps the GL path)
    "d3d11.dll", "dxgi.dll",
    # the custom frame's DWM edge - DwmExtendFrameIntoClientArea, the one pixel
    # of the shell's frame extended into the client's top that keeps the Win11
    # rounding and the snap offers
    "dwmapi.dll",
}


class Report:
    def __init__(self, quiet=False):
        self.rows = []
        self.quiet = quiet

    def ok(self, cond, label, detail=""):
        self.rows.append((bool(cond), label, detail))
        if self.quiet:
            return bool(cond)
        print("  %s  %s%s" % ("ok  " if cond else "FAIL", label,
                              ("  " + detail) if detail else ""))
        return bool(cond)

    def fails(self):
        return [r[1] for r in self.rows if not r[0]]


class PE:
    """Just enough PE to read data directories, sections, resources and imports."""

    def __init__(self, data):
        self.d = data
        if data[:2] != b"MZ":
            raise SystemExit("not an MZ image")
        off = struct.unpack_from("<I", data, 0x3C)[0]
        if data[off:off + 4] != b"PE\0\0":
            raise SystemExit("no PE signature")
        coff = off + 4
        self.machine, self.nsec = struct.unpack_from("<HH", data, coff)
        sizeopt = struct.unpack_from("<H", data, coff + 16)[0]
        self.opt = coff + 20
        self.plus = struct.unpack_from("<H", data, self.opt)[0] == 0x20b
        ddoff = self.opt + (112 if self.plus else 96)
        nrd = struct.unpack_from("<I", data, ddoff - 4)[0]
        self.dd = [struct.unpack_from("<II", data, ddoff + 8 * i)
                   for i in range(min(nrd, 16))]
        self.sections = []
        s = self.opt + sizeopt
        for i in range(self.nsec):
            e = data[s + 40 * i: s + 40 * (i + 1)]
            name = e[:8].rstrip(b"\0").decode("ascii", "replace")
            vsize, va, raw, ptr = struct.unpack_from("<IIII", e, 8)
            self.sections.append((name, va, vsize, raw, ptr))

    def off_of(self, rva):
        for _, va, vsize, raw, ptr in self.sections:
            if va <= rva < va + max(raw, vsize):
                return ptr + (rva - va)
        return None

    def cstr(self, off):
        end = self.d.find(b"\0", off)
        return self.d[off:end].decode("ascii", "replace")

    def imports(self):
        rva, _ = self.dd[1]
        out = []
        if not rva:
            return out
        for i in range(64):                       # 64 descriptors is generous
            d = self.off_of(rva + 20 * i)
            if d is None:
                break
            _orig, _ts, _fc, name_rva, _ft = struct.unpack_from("<IIIII", self.d, d)
            if not name_rva:
                break
            nmo = self.off_of(name_rva)
            if nmo is not None:
                out.append(self.cstr(nmo).lower())
        return out

    def resources(self):
        """{type_id: [(name_id, file_offset, size), ...]} for id-named entries.
        String-named entries are not listed under their type; their names are
        collected under key None as a list of str."""
        rva, _size = self.dd[2]
        res = {}
        strnames = []
        if not rva:
            return res
        base = self.off_of(rva)
        if base is None:
            return res

        def entries(off):
            named, ident = struct.unpack_from("<HH", self.d, off + 12)
            out, p = [], off + 16
            for _ in range(named + ident):
                out.append(struct.unpack_from("<II", self.d, p))
                p += 8
            return out

        for tname, tdata in entries(base):
            if tname & 0x80000000:
                continue
            toff = base + (tdata & 0x7FFFFFFF)
            for nname, ndata in entries(toff):
                if nname & 0x80000000:
                    # string-named resource: IMAGE_RESOURCE_NAME_STRING
                    nho = base + (nname & 0x7FFFFFFF)
                    clen = struct.unpack_from("<H", self.d, nho)[0]
                    strnames.append(self.d[nho + 2:nho + 2 + clen * 2]
                                    .decode("utf-16-le", "replace"))
                noff = base + (ndata & 0x7FFFFFFF)
                for _lname, ldata in entries(noff):
                    # the leaf is an IMAGE_RESOURCE_DATA_ENTRY: RVA then Size
                    lrva, lsize = struct.unpack_from("<II", self.d, base + ldata)
                    o = self.off_of(lrva)
                    if o is not None:
                        res.setdefault(tname & 0xFFFF, []).append((nname & 0xFFFF, o, lsize))
        res[None] = strnames
        return res


def verify(data, sheets, ico, rc_text, rep):
    pe = PE(data)
    # AMD64 (the win-x64 leg) or ARM64 (the win-arm64 cross leg): both are
    # PE32+ and everything below - imports, resources, version - reads the same.
    rep.ok(pe.machine in (0x8664, 0xAA64), "machine is AMD64 or ARM64",
           "0x%04x" % pe.machine)
    rep.ok(pe.plus, "optional header is PE32+ (64 bit)")
    rep.ok(any(s[0] == ".rsrc" for s in pe.sections), "a .rsrc section exists",
           ", ".join(s[0] for s in pe.sections))

    # ---- imports: a single file, or it is not a single file ------------------
    imps = pe.imports()
    extra = sorted(n for n in imps if n not in ALLOWED_IMPORTS)
    rep.ok(not extra, "no runtime DLL beyond the system set", ", ".join(extra))
    rep.ok(all(not any(b in n for b in ("libgcc", "winpthread", "vcruntime",
                                        "msvcp", "stdc++")) for n in imps),
           "no MinGW/MSVC runtime DLL shipped alongside")

    # ---- resources: the counts, in the order a missing one is diagnosed -----
    rsrc = pe.resources()
    # The icon ships twice on purpose: once under numeric ID 1 (Explorer and
    # the exe properties dialog) and once under the string name "RGFW_ICON"
    # (RGFW's Win32 backend loads its window-class icon by that name and falls
    # back to the generic IDI_APPLICATION when the lookup fails), hence 14 and
    # 2 instead of 7 and 1.
    for t, want in ((RT_ICON, 14), (RT_GROUP_ICON, 2), (RT_VERSION, 1), (RT_MANIFEST, 1)):
        got = len(rsrc.get(t, []))
        rep.ok(got == want, "resource type %d count" % t, "got %d, want %d" % (got, want))

    names = rsrc.get(None, [])
    rep.ok("RGFW_ICON" in names,
           "a resource named RGFW_ICON exists (RGFW's window-class icon lookup)",
           "string names present: %s" % (", ".join(sorted(set(names))) or "none"))

    def payload(tid):
        if not rsrc.get(tid):
            return b""
        _, o, l = rsrc[tid][0]
        return data[o:o + l]

    man = payload(RT_MANIFEST)
    rep.ok(b"dpiAware" in man, "manifest declares dpiAware")
    # `pm` is the 2005 WindowsSettings spelling, `per-monitor-aware` the 2016 one.
    # `system` alone stretches the whole window on a scaled monitor, with nothing
    # in the build to show it.
    rep.ok(b">pm<" in man or b"per-monitor-aware" in man,
           "manifest is per-monitor DPI aware, not system-only")
    rep.ok(b"asInvoker" in man, "manifest requests asInvoker (no elevation shim)")
    rep.ok(b"<trustInfo" in man, "manifest carries a trustInfo block")
    rep.ok(b"Microsoft.Windows.Common-Controls" in man,
           "manifest asks for common controls v6")

    ver = payload(RT_VERSION)
    sig = ver.find(b"\xbd\x04\xef\xfe")
    rep.ok(sig >= 0, "VS_FIXEDFILEINFO signature present")
    if sig >= 0:
        fms, fls = struct.unpack_from("<II", ver, sig + 8)
        got = "%d.%d.%d.%d" % (fms >> 16, fms & 0xFFFF, fls >> 16, fls & 0xFFFF)
        want = ""
        if rc_text and "FILEVERSION" in rc_text:
            want = ".".join(x.strip() for x in
                            rc_text.split("FILEVERSION", 1)[1].split("\n")[0].split(","))
        rep.ok(got == want or not want, "file version matches res/resources.rc",
               "exe %s, rc %s" % (got, want or "?"))
    for label in ("ProductName", "FileDescription", "CompanyName", "OriginalFilename"):
        rep.ok(label.encode("utf-16-le") in ver, "version info carries %s" % label)

    # ---- the pictures are the ones that were generated ----------------------
    # The sprite sheets are incompressible, so bin2c keeps them in raw DEFLATE
    # stored blocks and their bytes sit in the image unmodified. A slice from the
    # middle proves the sheet in the .exe is the one on disk, not an older one a
    # stale ng_res_data.h left behind. Both sheets are checked because a build
    # that refreshed only the 16 px one would look exactly right on the machine
    # that built it, while a 2x display picks the other.
    for name, sheet in sheets:
        if not sheet:
            continue
        mid = len(sheet) // 2
        rep.ok(sheet[mid:mid + 64] in data,
               "the current %s sheet is embedded verbatim" % name,
               "64 B at offset %d" % mid)

    # and every entry of the .ico windres was told to put in .rsrc
    if ico:
        n = struct.unpack_from("<H", ico, 4)[0]
        for i in range(n):
            b = 6 + 16 * i                        # ICONDIR(6) + ICONDIRENTRY(16*n)
            w, h = ico[b], ico[b + 1]             # a zero byte means 256
            _planes, bpp = struct.unpack_from("<HH", ico, b + 4)
            size, off = struct.unpack_from("<II", ico, b + 8)
            rep.ok(ico[off:off + size] in data,
                   "icon entry %dx%d %dbpp present verbatim" % (w or 256, h or 256, bpp),
                   "%d bytes" % size)
        rep.ok(n == 7, "the .ico carries the expected number of sizes", "%d" % n)


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    selftest = "--selftest" in argv
    path = args[0] if args else "build/win-x64/sqlon.exe"
    # the last file named is the .ico; everything between the binary and it is a
    # sprite sheet that has to be present in the image
    sheet_ps = args[1:-1] if len(args) > 2 else ["res/icon16.png", "res/icon32.png"]
    ico_p = args[-1] if len(args) > 2 else "res/sqlon.ico"

    data = open(path, "rb").read()
    sheets = [(s.rsplit("/", 1)[-1], open(s, "rb").read()) for s in sheet_ps]
    sheet = sheets[0][1]
    ico = open(ico_p, "rb").read() if ico_p else b""
    try:
        rc = open("res/resources.rc", encoding="utf-8", errors="replace").read()
    except OSError:
        rc = ""

    if not selftest:
        print("== %s (%d bytes), imports: %s" % (path, len(data),
                                                 ", ".join(PE(data).imports())))
    rep = Report()
    verify(data, sheets, ico, rc, rep)
    fails = len(rep.fails())
    print("%d checks, %d failures" % (len(rep.rows), fails))

    if selftest:
        print("== mutating a copy and requiring the matching check to fail")
        probe = sheet[len(sheet) // 2:len(sheet) // 2 + 64]
        probe2 = sheets[1][1][len(sheets[1][1]) // 2:][:64] if len(sheets) > 1 else b""
        mutations = [
            # (label, in-place byte substitutions of equal length, expectation)
            ("system-DPI-only manifest",
             [(b"<dpiAware>pm</dpiAware>", b"<dpiAware>sy</dpiAware>"),
              (b"per-monitor-aware", b"system-aware-xyzw")],
             "manifest is per-monitor DPI aware, not system-only"),
            ("elevation shim back in",
             [(b"asInvoker", b"invkroXXr")],
             "manifest requests asInvoker (no elevation shim)"),
            ("trustInfo block removed",
             [(b"<trustInfo", b"<trustInfX")],
             "manifest carries a trustInfo block"),
            ("a MinGW runtime DLL pulled into the link",
             [(b"msvcrt.dll", b"msvcp-140.")],
             "no runtime DLL beyond the system set"),
        ]
        bad = 0
        for label, subs, expect in mutations:
            mut = bytearray(data)
            for a, b in subs:
                if len(a) != len(b) or a not in data:
                    raise SystemExit("bad mutation %r: length %d/%d, present %s"
                                     % (a, len(a), len(b), a in data))
                i = -1
                while True:
                    i = mut.find(a, i + 1)
                    if i < 0:
                        break
                    mut[i:i + len(a)] = b
            rep2 = Report(quiet=True)
            verify(bytes(mut), sheets, ico, rc, rep2)
            got = expect in rep2.fails()
            print("  %s  %-38s -> %s" % ("ok  " if got else "FAIL", label, expect))
            bad += 0 if got else 1

        # Mutations that are not a byte swap in a string: stamp the version
        # number, move the sheet, and hand the verifier an .ico missing a size.
        mut = bytearray(data)
        i = mut.find(b"\xbd\x04\xef\xfe")
        struct.pack_into("<II", mut, i + 8, 0x00090000, 0x00000000)   # 9.0.0.0
        rep2 = Report(quiet=True)
        verify(bytes(mut), sheets, ico, rc, rep2)
        got = "file version matches res/resources.rc" in rep2.fails()
        print("  %s  %-38s -> %s" % ("ok  " if got else "FAIL",
                                     "version resource stamped differently",
                                     "file version matches res/resources.rc"))
        bad += 0 if got else 1

        for which, pr, label in ((0, probe, "an older icon sheet in the binary"),
                                 (1, probe2, "an older 2x icon sheet in the binary")):
            if not pr:
                continue
            mut = bytearray(data)
            i = data.find(pr)
            mut[i + 20:i + 40] = bytes(20)                # sheet present but altered
            rep2 = Report(quiet=True)
            verify(bytes(mut), sheets, ico, rc, rep2)
            want = "the current %s sheet is embedded verbatim" % sheets[which][0]
            got = want in rep2.fails()
            print("  %s  %-38s -> %s" % ("ok  " if got else "FAIL", label, want))
            bad += 0 if got else 1

        n = struct.unpack_from("<H", ico, 4)[0]
        entries = [ico[6 + 16 * i: 6 + 16 * (i + 1)] for i in range(n)]
        one = struct.pack("<HHH", 0, 1, n - 1) + b"".join(entries[1:]) + \
            ico[6 + 16 * n:]
        rep2 = Report(quiet=True)
        verify(data, sheets, one, rc, rep2)
        got = "the .ico carries the expected number of sizes" in rep2.fails()
        print("  %s  %-38s -> %s" % ("ok  " if got else "FAIL",
                                     "an .ico with one size removed",
                                     "the .ico carries the expected number of sizes"))
        bad += 0 if got else 1

        print("selftest: %d mutations, %d not detected"
              % (len(mutations) + 2 + len(sheets), bad))
        return 1 if (bad or fails) else 0
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

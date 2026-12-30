#!/bin/sh
# Build the SQL Server backend's dependencies as STATIC Windows libraries, cross
# compiled from Linux with mingw-w64. This is what `make windows-tds` links: the
# resulting .exe imports only operating-system DLLs, so the download stays one file.
#
#   sh tools/winbackend.sh [prefix]
#       prefix  default: $HOME/backend-builds/sqlon-winbackend (x64) or
#               sqlon-winbackend-arm64 (arm64); the Makefile names it always
#
# The target triple comes from SQLON_WIN_TRIPLE: x86_64-w64-mingw32 (the
# default, the x64 leg) or aarch64-w64-mingw32 (the ARM64 cross leg; the
# Makefile's TRIPLE=win-arm64 sets it). No Ubuntu or Debian package ships an
# aarch64-w64-mingw32 compiler - measured 2026-12-29 across noble/jammy/
# plucky/questing and Debian trixie/bookworm: only the i686 and x86-64
# variants exist. The ARM64 leg therefore uses the llvm-mingw toolchain
# (clang + the mingw-w64 headers), whose aarch64-w64-mingw32-gcc/windres/
# strip/objdump are exactly the names this script and the Makefile use. One
# toolchain compiles all three projects: mixing a clang-target OpenSSL with a
# gcc-built FreeTDS (or either with the app) is how a static link breaks.
#
# Both projects are left as .a archives:
#
#   <prefix>/ftds/include/sybdb.h        the DB-Library headers
#   <prefix>/ftds/lib/libsybdb.a         dblib + the TDS protocol core (one
#                                        convenience archive, 60 members - the tds
#                                        objects are inside it, so the library links
#                                        one archive, not four)
#   <prefix>/openssl/lib64/libssl.a      TLS, for FreeTDS' encryption levels
#   <prefix>/openssl/lib64/libcrypto.a
#
# Versions are pinned so the link is reproducible: an unpinned "latest" turns a
# working build into a bisect. Both are fetched only if the tarball is missing.
#
# Two deliberate choices, both measured rather than assumed:
#
#   FreeTDS is configured with --disable-odbc: the console links DB-Library, and
#   the ODBC driver costs time and drags in a driver manager nobody uses.
#
#   OpenSSL is configured `no-asm` when nasm is absent - FreeTDS needs no patch,
#   but OpenSSL's hand-written x86 asm needs an assembler that speaks the Windows
#   object format. With nasm present the asm is used.
#
# pkg-config cannot see a cross-compiled OpenSSL and FreeTDS asks pkg-config, so
# the flags are handed to it directly (OPENSSL_CFLAGS / OPENSSL_LIBS). FreeTDS'
# --with-openssl-include / --with-openssl-lib options do not exist; passing them
# is accepted and ignored, which is worse than failing.

set -e

# Default matches the Makefile's WINBACKEND: the bare run and the Makefile must
# build into the same tree, or two dependency trees end up under the same
# command names. The arm64 triple gets its own tree: the x64 and ARM64 archives
# are not interchangeable, and one shared prefix would silently serve the wrong
# one to whichever link ran last.
HOST=${SQLON_WIN_TRIPLE:-x86_64-w64-mingw32}
case $HOST in
  aarch64*) DEF=$HOME/backend-builds/sqlon-winbackend-arm64 ;;
  x86_64*)  DEF=$HOME/backend-builds/sqlon-winbackend ;;
  *) echo "SQLON_WIN_TRIPLE=$HOST: this script builds x86_64-w64-mingw32 and aarch64-w64-mingw32"; exit 1 ;;
esac
PREFIX=${1:-$DEF}
# Algorithm families this program can never negotiate, off by default. Measured on
# the shipped .exe: 6,321,152 -> 5,855,744 bytes (.text -458,732). The guard is the
# live tier, not the size: 2012 is the server that negotiates plain DHE and behaves
# identically trimmed and untrimmed (`opened=1`, one handshake, the server's own
# encrypt report under `require`) - the assertion that fails if a trim removes a
# suite the server actually reaches for.
#
# What stays in: RSA, DHE, ECDHE, AES-CBC, AES-GCM, SHA-1/SHA-2, X.509 verification
# and TLS 1.0-1.3 - the floors the older instances need. `OSSL_EXTRA=""` builds the
# full library again if a server ever needs a family this list drops.
# PE carries exception/unwind tables (.pdata/.xdata) per function. The libraries
# keep them by default - a measured answer, not an assumption: turning them off
# removed the tables (216,024 -> 8,716 bytes; objdump counts 57 .xdata sections vs
# 0) but the .exe only got 39,424 bytes smaller, because .text grew 167 KB in the
# same link (OpenSSL +150 KB, FreeTDS +15 KB) - growth measured and unexplained.
# The trade is decided: 39 KB is not worth having no stack unwind through the TLS
# and driver frames, where a crash would actually be. Set
# NOUWIND="-fno-asynchronous-unwind-tables -fno-unwind-tables" to rebuild without them.
NOUWIND=${NOUWIND-}
# BKCFLAGS goes to both libraries' compiles: the linker cannot re-optimise an
# object, so a flag that changes code (or section granularity) must be set when
# the objects are made. -flto on both sides is measured, not assumed: the Windows
# .exe went 5,121,024 -> 4,769,792 bytes (-351,232, -6.9%) where LTO on our own
# code alone bought 17 KB; an archive without -flto is opaque to the linker's LTO
# pass. The guard that made this adoptable: one probe program linked against each
# backend, run under wine against all three live servers at off/request/require -
# identical results, including 2012 and 2025 completing handshakes and 2000
# correctly refusing TLS. Set BKCFLAGS="" for the old build.
BKCFLAGS=${BKCFLAGS--flto}
# BKJOBS caps the library builds' parallelism. Default nproc, which is right until
# the machine is memory-limited: an LTO compile of OpenSSL at -j14 dies in the
# compiler, and a killed compiler reports itself as a truncated log line rather
# than a failure. Lower it when the box is tight.
BKJOBS=${BKJOBS-$(nproc)}
OSSL_EXTRA=${OSSL_EXTRA-no-aria no-bf no-camellia no-cast no-des no-mdc2 no-rc2 no-rc4 no-rc5 no-seed no-sm2 no-sm3 no-sm4 no-whirlpool no-rmd160 no-comp no-dtls no-psk no-srp no-ts no-cmp no-ct no-siphash no-scrypt no-rfc3779}
FREETDS=1.6
OPENSSL=3.0.18
# Supply chain: every pinned tarball is verified by sha256 after download (see
# fetch below); unpacking unverified bytes is refused. Hashes computed by
# downloading each tarball from its upstream URL and running sha256sum on it
# (2026-12-12). OpenSSL 3.0 is an EOL series; it stays pinned for compatibility
# with this program's TLS floors, and re-pinning it is a deliberate act, not a
# drive-by. This block is the canonical supply-chain copy: tools/linuxbackend.sh
# and tools/osxbackend.sh pin the same hashes and point here.
# openssl-3.0.18.tar.gz: identical from GitHub and openssl.org, and equal to the
# upstream-published openssl-3.0.18.tar.gz.sha256 that ships beside the release.
OPENSSL_SHA256=d80c34f5cf902dccf1f1b5df5ebb86d0392e37049e5d73df1b3abae72e4ffe8b
# FreeTDS comes from exactly ONE place: the GitHub RELEASE asset for the v1.6
# tag (freetds-1.6.tar.bz2). The hash below is the digest GitHub itself
# publishes beside the asset (GET api.github.com/repos/FreeTDS/freetds/
# releases/tags/v1.6 -> assets[].digest), so the pin is upstream-verified, not
# just a local sha256sum. Release assets are immutable; the two sources this
# script tried before were not, and one of them could not build at all:
#   - www.freetds.org/files/stable/freetds-patched.tar.gz is a MOVING target:
#     it tracks the latest stable release, so its bytes drift between releases
#     and a sha MISMATCH discards it. A moving target cannot be sha-pinned.
#   - github.com/FreeTDS/freetds/archive/refs/tags/v1.6.tar.gz is a GIT
#     archive: autotools sources only (configure.ac + autogen.sh, NO generated
#     ./configure), so ./configure died with exit 127. The release tarball
#     carries the pre-generated configure (AC_INIT FreeTDS 1.6).
# A git tag can also be force-moved, which is the second reason to pin a
# release asset rather than a tag archive. fetch() below still takes a mirror
# list (OpenSSL uses two); FreeTDS deliberately has one.
FREETDS_SHA256=1f755466ac0fd08682726975b474e352134541d191f613dac0035d8fd988b8e0
DL=${PREFIX}/dl
mkdir -p "$DL" "$PREFIX"

have() { command -v "$1" >/dev/null 2>&1; }
have "$HOST-gcc" || {
    echo "no $HOST-gcc on PATH: install the mingw-w64 toolchain for $HOST"
    echo "  x86_64:   apt install gcc-mingw-w64-x86-64-win32"
    echo "  aarch64:  the llvm-mingw release (no distro package exists for this target)"
    exit 1
}
# CC has to be given to FreeTDS' configure explicitly, and ONLY there - exporting
# it globally breaks OpenSSL instead, whose Configure already applies
# --cross-compile-prefix and so builds "x86_64-w64-mingw32-x86_64-w64-mingw32-gcc"
# and dies with "not found". The two build systems take the same intention in
# opposite ways.

fetch() { # fetch <file> <sha256> <url> [<sha256> <url>...] - the first URL that
          # answers AND whose bytes match the pinned sha256 wins. A mismatch is
          # discarded and the next mirror is tried; with no mirror answering with
          # the pinned hash the script aborts (set -e) rather than unpack bytes
          # nobody vouched for.
    f=$1; shift
    [ -s "$DL/$f" ] && { echo "have $f"; return 0; }
    while [ $# -gt 0 ]; do
        want=$1; u=$2; shift 2
        echo "fetching $u"
        # curl has no --directory option (--output-dir is newer than the curl on this
        # machine, which answered "option --directory: is unknown" and then reported a
        # fetch failure for a file never attempted); cd is what works on every curl.
        # -o with the name we look for, not -O with the URL's name: freetds.org's file
        # is "freetds-patched.tar.gz" and GitHub's "v1.6.tar.gz", so with -O both
        # downloads succeeded and both were reported "could not fetch" because the
        # check afterwards looked for a third name.
        if curl -sSL -o "$DL/$f" "$u" && [ -s "$DL/$f" ]; then
            got=$(sha256sum "$DL/$f" | awk '{print $1}')
            if [ "$got" = "$want" ]; then
                echo "$f: sha256 verified"
                return 0
            fi
            echo "$f: sha256 MISMATCH - got $got, want $want; discarding"
            rm -f "$DL/$f"
        fi
    done
    echo "could not fetch $f: no mirror answered with the pinned sha256"
    return 1
}

# A stamp of the flags these libraries were compiled with. A non-LTO link command
# cannot tell an archive holds LTO bitcode until it fails with a plugin message
# that reads like a broken toolchain; the Makefile reads this file and puts -flto
# on the link. A stamp disagreeing with what this script would use now means the
# cached libraries are stale, so they are rebuilt rather than silently reused -
# how a "size optimization that did nothing" would otherwise be read.
STAMP=$PREFIX/bkcflags
stale=""
if [ -d "$PREFIX/openssl" ] || [ -d "$PREFIX/ftds" ]; then
    if [ ! -f "$STAMP" ]; then
        # Libraries with no stamp have unknown provenance: built before this check
        # existed, or by hand. Stamping them with the flags in use now would claim a
        # compile that was never observed, so they are rebuilt instead.
        echo "existing libraries carry no stamp - rebuilding to known flags"
        stale=1
    elif [ "$(cat "$STAMP")" != "$BKCFLAGS" ]; then
        echo "backend flags changed (was: $(cat "$STAMP")  now: $BKCFLAGS) - rebuilding"
        stale=1
    fi
fi
[ -n "$stale" ] && rm -rf "$PREFIX/openssl" "$PREFIX/ftds" "$STAMP"
true

# ------------------------------------------------------------------ OpenSSL ----
OSPREFIX=$PREFIX/openssl
if [ ! -f "$OSPREFIX/lib64/libssl.a" ] && [ ! -f "$OSPREFIX/lib/libssl.a" ]; then
    fetch "openssl-$OPENSSL.tar.gz" \
        "$OPENSSL_SHA256" "https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL/openssl-$OPENSSL.tar.gz" \
        "$OPENSSL_SHA256" "https://www.openssl.org/source/old/3.0/openssl-$OPENSSL.tar.gz"
    rm -rf "$DL/openssl-$OPENSSL"
    tar xzf "$DL/openssl-$OPENSSL.tar.gz" -C "$DL"
    # The x86 asm exists only for the x86_64 target: for aarch64 it is off
    # unconditionally (nasm cannot assemble it, and OpenSSL's aarch64 perlasm
    # targets ELF, not PE).
    ASMOPT=no-asm
    case $HOST in
      x86_64*) have nasm && ASMOPT="" && echo "nasm found: building the assembler paths" ;;
    esac
    # OpenSSL 3.0.18 ships no aarch64-windows target: mingw/mingw64 are x86
    # (-m32/-m64, x86 asm), VC-WIN64A/WIN64I need MSVC. The target file added
    # below is the minimal alternative, measured end to end: it inherits the
    # proven mingw64 - whose sys_id MINGW64 and SIXTY_FOUR_BIT are what an
    # aarch64 build wants, and whose -m64 the ARM64 toolchain's clang ignores
    # (measured: rc=0, ARM64 COFF out) - and only replaces the
    # resource-compiler flag. mingw64's shared_rcflag "--target=pe-x86-64"
    # stamps every .res object x64 and the link then dies with "machine type
    # x64 conflicts with arm64"; llvm-rc has no pe-arm64 alias (measured:
    # "Unsupported architecture in target"), but the wrapper's default target
    # is already the right machine, so the flag names it as a full triple.
    # The name carries the mingw prefix on purpose: the build.info files gate
    # Windows-only app sources (win32_init.c and friends) on
    # target =~ /^(?:VC-|mingw|BC-)/, and a name outside that prefix links
    # apps/openssl.exe with "undefined symbol: win32_utf8argv" (measured).
    OSSTARGET=mingw64
    case $HOST in
      aarch64*)
        OSSTARGET=mingw-arm64
        cat > "$DL/openssl-$OPENSSL/Configurations/90-mingw-arm64.conf" <<'EOF'
# Added by tools/winbackend.sh at build time - not an OpenSSL 3.0.18 file.
# Inherits the x64-proven mingw64 target; the one change is the resource
# compiler flag (see the script for the measurements).
"mingw-arm64" => {
    inherit_from  => [ "mingw64" ],
    shared_rcflag => "--target=aarch64-w64-windows-gnu",
},
EOF
        ;;
    esac
    cd "$DL/openssl-$OPENSSL"
    # `static` is not a word the target understands ("target already
    # defined"); no-shared is what produces static libraries there.
    # OSSL_EXTRA is how the trimmed build is produced: the same source and version
    # with never-negotiable algorithm families switched off. An environment override
    # rather than a second script because a copy would drift from the pinned
    # versions and mirror list - where "working build turned into a bisect" comes from.
    perl Configure $OSSTARGET --cross-compile-prefix=$HOST- \
        --prefix="$OSPREFIX" --openssldir="$OSPREFIX/ssl" \
        no-shared no-tests no-ui-console no-engine no-dso $ASMOPT $OSSL_EXTRA \
        $NOUWIND $BKCFLAGS
    make -j"$BKJOBS" > /dev/null
    make install_sw > /dev/null
fi
ls "$OSPREFIX"/lib64/libssl.a "$OSPREFIX"/lib64/libcrypto.a 2>/dev/null \
    || ls "$OSPREFIX"/lib/libssl.a "$OSPREFIX"/lib/libcrypto.a
echo "OpenSSL static libraries for Windows: ok"

# ------------------------------------------------------------------ FreeTDS ----
FTPREFIX=$PREFIX/ftds
if [ ! -f "$FTPREFIX/lib/libsybdb.a" ]; then
    # One mirror, verified above: the immutable GitHub release asset. tar -j
    # needs bzip2, which ships in the ubuntu-24.04 CI image (and most dev
    # boxes); the script's own `have` check above is for the compiler, not for
    # this.
    fetch "freetds-$FREETDS.tar.bz2" \
        "$FREETDS_SHA256" "https://github.com/FreeTDS/freetds/releases/download/v$FREETDS/freetds-$FREETDS.tar.bz2"
    rm -rf "$DL/freetds-$FREETDS"
    tar xjf "$DL/freetds-$FREETDS.tar.bz2" -C "$DL"
    SRC=$DL/freetds-$FREETDS
    [ -d "$SRC" ] || { echo "unpack produced no $SRC; dl holds: $(ls "$DL")"; exit 1; }
    cd "$SRC"
    OSSSL_LIBDIR=$OSPREFIX/lib64
    [ -d "$OSSSL_LIBDIR" ] || OSSSL_LIBDIR=$OSPREFIX/lib
    # CC is named here because `make winbackend` exports the Makefile's own CC
    # (native gcc) into the recipe, and configure then cross-compiles nothing: its
    # log reports "...default output file name... a.out" instead of "a.exe" and dies
    # in a conftest that cannot see getpeername - reading like a broken tree or
    # toolchain, not a cross-compile that silently stopped. A direct
    # `sh tools/winbackend.sh` does not hit this, which is how one invocation worked
    # and the other did not on the same machine and files.
    OPENSSL_CFLAGS="-I$OSPREFIX/include" \
    OPENSSL_LIBS="-L$OSSSL_LIBDIR -lssl -lcrypto -lcrypt32 -ladvapi32 -lgdi32 -lws2_32 -llz32" \
        CC="$HOST-gcc" \
        ./configure --host=$HOST --prefix="$FTPREFIX" \
            --enable-static --disable-shared --disable-odbc --disable-libiconv \
            --with-openssl="$OSPREFIX" > "$PREFIX/freetds-configure.log" 2>&1
    grep -q "HAVE_OPENSSL 1" include/config.h || {
        echo "FreeTDS did not take OpenSSL - see $PREFIX/freetds-configure.log"
        exit 1
    }
    # The guard exists because the alternative is a library that links, connects and
    # answers every encryption level the same way: `make sqltest` measures handshake
    # line counts, and a build with no TLS would produce the off row three times and
    # look like a passing run.
    echo "FreeTDS for Windows: TLS compiled in (HAVE_OPENSSL 1)"
    # CFLAGS is set here and deliberately NOT on the ./configure line: either -flto
    # or an explicit -g -O2 there breaks configure's own probes (it stops at
    # "Cannot find a type to use in place of socklen_t", conftest failing on an
    # implicit getpeername) - configure appends the flags its probes depend on to an
    # unset CFLAGS, and a command-line assignment replaces them. Flags that change
    # code belong where the objects are compiled. But a made-up CFLAGS passed to
    # make also drops what configure composed there (the OpenSSL include path,
    # -Wdeclaration-after-statement, -Werror=implicit-function-declaration), so the
    # compile dies on `openssl/ssl.h: No such file or directory`. Hence: read back
    # the composed value and append to it.
    GENFCFLAGS=$(sed -n 's/^CFLAGS = //p' src/Makefile | head -1)
    make -C src -j"$BKJOBS" CFLAGS="$GENFCFLAGS $NOUWIND $BKCFLAGS" > /dev/null
    make install > /dev/null
fi
# What the Windows link takes from this tree: the archive, and the header
# dat_db.h includes (the Makefile compiles with -I$(WINFTDS)/include). A
# missing one reads as a cryptic link step later, so it is checked here, on
# both the fresh-build and the reuse path. There is no TLS re-check: the
# guard is the post-configure grep in the build block above, which fails the
# build, and a reused library only reaches this point with a matching stamp
# - it passed that guard when it was built. The installed tree carries no
# config.h for a second check: the post-configure grep is the only TLS guard.
ls "$FTPREFIX/lib/libsybdb.a" "$FTPREFIX/include/sybdb.h" > /dev/null
printf '%s\n' "$BKCFLAGS" > "$STAMP"
echo "libsybdb.a for Windows: ok"
echo
echo "built under $PREFIX"
echo "  FreeTDS  $FTPREFIX"
echo "  OpenSSL  $OSPREFIX"

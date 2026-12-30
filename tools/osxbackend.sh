#!/bin/sh
# Build the SQL Server backend's dependencies as STATIC libraries for THIS
# machine's architecture, natively - the macOS counterpart of
# tools/linuxbackend.sh. This is what `make sqlon-mac SQLO_STATIC_TDS=<prefix>`
# links: the resulting sqlon/headless binaries import only system libraries
# (Cocoa/CoreVideo/IOKit/libSystem), so they need no freetds or openssl
# packages installed - the macOS release parity with the Linux and Windows
# backends.
#
#   sh tools/osxbackend.sh [prefix]   default: $HOME/backend-builds/sqlon-mac-<arch>
#
# Both projects build natively (the CI macOS runners are native per arch,
# arm64 and x86_64 alike - there is no cross leg, the same reason the Linux
# script has no cross-compile prefix) and are left as .a archives:
#
#   <prefix>/ftds/include/sybdb.h        the DB-Library headers
#   <prefix>/ftds/lib/libsybdb.a         dblib + the TDS protocol core (one
#                                        convenience archive, as on Linux)
#   <prefix>/openssl/lib/libssl.a        TLS, for FreeTDS' encryption levels
#   <prefix>/openssl/lib/libcrypto.a
#
# Versions are pinned so the link is reproducible: an unpinned "latest" turns a
# working build into a bisect. Same tarballs, same sha256 pins, same mirrors as
# tools/linuxbackend.sh - one backend, three hosts. The pins are
# platform-independent source; this script introduces no download of its own.
#
# macOS deltas from the Linux script, each a consequence of the platform:
#
#   OpenSSL gets an explicit Configure target - darwin64-arm64-cc or
#   darwin64-x86_64-cc, picked from uname -m. On Linux, Configure auto-picks
#   the host target (linux-x86_64, linux-aarch64, ...); the darwin targets are
#   not auto-detected, and the -cc suffix is what makes the target compile
#   with cc/clang (darwin-common sets CC=cc itself).
#
#   The sha256 check runs shasum -a 256 when sha256sum is absent: macOS ships
#   perl's shasum, not coreutils' sha256sum.
#
#   The job count falls back to sysctl -n hw.ncpu: macOS has no nproc.
#
#   OpenSSL's libdir is lib on every arch (no lib64 split), but the checks
#   below still look in both directories - the Makefile's link wildcards both,
#   and a gate should not depend on a layout choice the platform happens to
#   make.
#
# FreeTDS needs no macOS-specific configure flag: its configure knows darwin*
# natively (the host_os case sets tds_macosx and defines _DARWIN_C_SOURCE) and
# ships replacements for the functions a system may lack (strlcpy, strlcat,
# poll, asprintf, ... - src/replacements/). The --disable-odbc /
# --disable-libiconv / --with-openssl choices are the Linux backend's, carried
# over unchanged; --with-openssl=DIR's own probe hardcodes $dir/lib, which is
# exactly where macOS's OpenSSL lands.
#
# pkg-config cannot see a hand-built OpenSSL and FreeTDS asks pkg-config, so
# the flags are handed to it directly (OPENSSL_CFLAGS / OPENSSL_LIBS) - the
# same lesson as the Linux and Windows scripts.

set -e

# Default follows the Makefile's LBTDS: one name per arch, under the same
# backend-builds tree as the Linux and Windows ones.
PREFIX=${1:-$HOME/backend-builds/sqlon-mac-$(uname -m)}
# The arch this script can build: the two macOS release legs. uname -m says
# "arm64" on Apple Silicon and "x86_64" on Intel; the aarch64 spelling is
# accepted too - it never appears from uname, but a hand-set environment
# should not die on a spelling.
ARCH=$(uname -m)
case $ARCH in
    arm64|aarch64) OSSTGT=darwin64-arm64-cc ;;
    x86_64)        OSSTGT=darwin64-x86_64-cc ;;
    *) echo "unsupported macOS arch: $ARCH (want arm64 or x86_64)"; exit 1 ;;
esac
# Algorithm families this program can never negotiate, off by default - the
# same list the Linux and Windows backends use, for the same reason (measured
# there: 6,321,152 -> 5,855,744 bytes on the shipped .exe). The guard is the
# live tier, not the size: 2012 is the server that negotiates plain DHE and
# behaves identically trimmed and untrimmed. `OSSL_EXTRA=""` builds the full
# library again if a server ever needs a family this list drops.
# NOUWIND: the unwind-table decision is the Windows/Linux backends', carried
# over unchanged (mach-O keeps unwind info in __TEXT.__unwind_info; a crash
# inside a TLS frame is worth more than the bytes). Set
# NOUWIND="-fno-asynchronous-unwind-tables -fno-unwind-tables" to rebuild
# without them.
NOUWIND=${NOUWIND-}
# BKCFLAGS goes to both libraries' compiles: the linker cannot re-optimise an
# object, so a flag that changes code must be set when the objects are made.
# The Makefile reads the stamp below to put the same flag on the link. Set
# BKCFLAGS="" for the old build. Apple clang carries -flto; if a future Xcode
# ever breaks LTO here, this is the switch that says so in one place.
BKCFLAGS=${BKCFLAGS--flto}
# BKJOBS caps the library builds' parallelism. nproc is a GNU/coreutils tool
# macOS does not ship; sysctl -n hw.ncpu is the platform's answer. Lower it
# when the box is tight (an LTO compile of OpenSSL at high -j dies in the
# compiler, and a killed compiler reports itself as a truncated log line).
BKJOBS=${BKJOBS-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}
OSSL_EXTRA=${OSSL_EXTRA-no-aria no-bf no-camellia no-cast no-des no-mdc2 no-rc2 no-rc4 no-rc5 no-seed no-sm2 no-sm3 no-sm4 no-whirlpool no-rmd160 no-comp no-dtls no-psk no-srp no-ts no-cmp no-ct no-siphash no-scrypt no-rfc3779}
# CC is handed to FreeTDS' configure explicitly and ONLY there - the same
# lesson as the Linux and Windows scripts, which had to name the cross
# compiler for the same reason: `make` exports its own CC into the recipe, and
# a build system that silently takes a different compiler than the one tested
# is how a "working build turned into a bisect" starts. Natively the exported
# CC (cc = Apple clang) is the right one; naming it keeps the three scripts
# saying the same thing. OpenSSL's Configure gets no CC: the darwin64-*-cc
# target names the compiler itself.
CC=${CC:-cc}
FREETDS=1.6
OPENSSL=3.0.18
# Supply chain (pins, provenance, verification): see tools/winbackend.sh.
OPENSSL_SHA256=d80c34f5cf902dccf1f1b5df5ebb86d0392e37049e5d73df1b3abae72e4ffe8b
FREETDS_SHA256=1f755466ac0fd08682726975b474e352134541d191f613dac0035d8fd988b8e0
DL=${PREFIX}/dl
mkdir -p "$DL" "$PREFIX"

have() { command -v "$1" >/dev/null 2>&1; }
have "$CC" || { echo "no $CC: set CC or install a C compiler"; exit 1; }
have perl || { echo "no perl: OpenSSL's Configure is a perl script"; exit 1; }

# sha256_of <file> - the digest, whichever tool the platform ships: coreutils'
# sha256sum where it exists, macOS's own shasum -a 256 where it does not.
sha256_of() {
    if have sha256sum; then
        sha256sum "$1" | awk '{print $1}'
    else
        shasum -a 256 "$1" | awk '{print $1}'
    fi
}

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
        # -o with the name we look for, not -O with the URL's name, so the
        # sha256 check afterwards looks at the file this script wants.
        if curl -sSL -o "$DL/$f" "$u" && [ -s "$DL/$f" ]; then
            got=$(sha256_of "$DL/$f")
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

# A stamp of the flags these libraries were compiled with. The Makefile reads
# this file and puts -flto on the link when it says -flto; an LTO-bitcode
# archive linked without the flag fails with a plugin message that reads like
# a broken toolchain. A stamp disagreeing with what this script would use now
# means the cached libraries are stale, so they are rebuilt rather than
# silently reused.
STAMP=$PREFIX/bkcflags
stale=""
if [ -d "$PREFIX/openssl" ] || [ -d "$PREFIX/ftds" ]; then
    if [ ! -f "$STAMP" ]; then
        # Libraries with no stamp have unknown provenance: built before this
        # check existed, or by hand. Stamping them with the flags in use now
        # would claim a compile that was never observed, so they are rebuilt.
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
    # bsdtar (macOS's tar) reads -z and -j natively; no external gzip/bzip2.
    tar xzf "$DL/openssl-$OPENSSL.tar.gz" -C "$DL"
    cd "$DL/openssl-$OPENSSL"
    # The darwin target is named explicitly: unlike Linux, where Configure
    # auto-picks the host target, the darwin targets are not auto-detected,
    # and the -cc suffix is what makes the target compile with cc/clang.
    # no-shared is what produces the static libraries; no-zlib keeps the
    # library identical to the other backends', which carry no zlib. The trim
    # list (OSSL_EXTRA) and the unwind decision are the Windows/Linux
    # backends', carried over unchanged - every option in both lists is in
    # Configure's generic disable list and platform-independent.
    perl Configure "$OSSTGT" \
        --prefix="$OSPREFIX" --openssldir="$OSPREFIX/ssl" \
        no-shared no-tests no-dso no-engine no-ui-console no-zlib $OSSL_EXTRA \
        $NOUWIND $BKCFLAGS
    make -j"$BKJOBS" > /dev/null
    make install_sw > /dev/null
fi
# lib on every arch on macOS (no lib64 split), but both are checked, like the
# Linux script: the Makefile's link wildcards both, and a future layout change
# should fail this gate, not a cryptic link step.
ls "$OSPREFIX"/lib/libssl.a "$OSPREFIX"/lib/libcrypto.a 2>/dev/null \
    || ls "$OSPREFIX"/lib64/libssl.a "$OSPREFIX"/lib64/libcrypto.a
echo "OpenSSL static libraries for macOS ($ARCH): ok"

# ------------------------------------------------------------------ FreeTDS ----
FTPREFIX=$PREFIX/ftds
if [ ! -f "$FTPREFIX/lib/libsybdb.a" ]; then
    # One mirror, verified above: the immutable GitHub release asset.
    fetch "freetds-$FREETDS.tar.bz2" \
        "$FREETDS_SHA256" "https://github.com/FreeTDS/freetds/releases/download/v$FREETDS/freetds-$FREETDS.tar.bz2"
    rm -rf "$DL/freetds-$FREETDS"
    tar xjf "$DL/freetds-$FREETDS.tar.bz2" -C "$DL"
    SRC=$DL/freetds-$FREETDS
    [ -d "$SRC" ] || { echo "unpack produced no $SRC; dl holds: $(ls "$DL")"; exit 1; }
    cd "$SRC"
    # lib first on macOS (OpenSSL has no lib64 split there); the fallback
    # keeps the script honest if a layout ever changes.
    OSSSL_LIBDIR=$OSPREFIX/lib
    [ -d "$OSSSL_LIBDIR" ] || OSSSL_LIBDIR=$OSPREFIX/lib64
    # CC is named here for the same reason as in the Linux and Windows scripts:
    # `make macbackend` exports the Makefile's CC into the recipe, and
    # configure must take exactly that compiler, not whatever it would
    # otherwise probe for. Natively the exported CC is the right one, so this
    # is belt and braces - but the Windows script's lesson is that a configure
    # which silently picks a different compiler reads like a broken tree.
    OPENSSL_CFLAGS="-I$OSPREFIX/include" \
    OPENSSL_LIBS="-L$OSSSL_LIBDIR -lssl -lcrypto" \
        CC="$CC" \
        ./configure --prefix="$FTPREFIX" \
            --enable-static --disable-shared --disable-odbc --disable-libiconv \
            --with-openssl="$OSPREFIX" > "$PREFIX/freetds-configure.log" 2>&1
    grep -q "HAVE_OPENSSL 1" include/config.h || {
        echo "FreeTDS did not take OpenSSL - see $PREFIX/freetds-configure.log"
        exit 1
    }
    # The guard exists because the alternative is a library that links,
    # connects and answers every encryption level the same way: `make sqltest`
    # measures handshake line counts, and a build with no TLS would produce the
    # off row three times and look like a passing run.
    echo "FreeTDS for macOS ($ARCH): TLS compiled in (HAVE_OPENSSL 1)"
    # include/ first: its Makefile generates freetds/sysconfdir.h (and the
    # other generated headers), and src/ includes them - `make -C src` on a
    # fresh tree dies with "freetds/sysconfdir.h: No such file or directory"
    # in src/tds/config.c, because the top-level SUBDIRS order (include before
    # src) is what creates the file and -C src skips the directory that makes
    # it. include/ only generates headers, so it needs no CFLAGS of its own.
    make -C include -j"$BKJOBS" > /dev/null
    # CFLAGS is set here and deliberately NOT on the ./configure line: either
    # -flto or an explicit -g -O2 there breaks configure's own probes -
    # configure appends the flags its probes depend on to an unset CFLAGS, and
    # a command-line assignment replaces them. But a made-up CFLAGS passed to
    # make also drops what configure composed there, so the compile dies on a
    # missing header. Hence: read back the composed value and append to it.
    GENFCFLAGS=$(sed -n 's/^CFLAGS = //p' src/Makefile | head -1)
    make -C src -j"$BKJOBS" CFLAGS="$GENFCFLAGS $NOUWIND $BKCFLAGS" > /dev/null
    make install > /dev/null
fi
# What the macOS link takes from this tree: the archive and the header
# dat_db.h includes (the Makefile compiles with -I$(LBTDS)/ftds/include). A
# missing one reads as a cryptic link step later, so it is checked here, on
# both the fresh-build and the reuse path. No TLS re-check: the guard is the
# post-configure grep in the build block above, and a reused library only
# reaches this point with a matching stamp - it passed that guard when built.
ls "$FTPREFIX/lib/libsybdb.a" "$FTPREFIX/include/sybdb.h" > /dev/null
printf '%s\n' "$BKCFLAGS" > "$STAMP"
echo "libsybdb.a for macOS ($ARCH): ok"
echo
echo "built under $PREFIX"
echo "  FreeTDS  $FTPREFIX"
echo "  OpenSSL  $OSPREFIX"
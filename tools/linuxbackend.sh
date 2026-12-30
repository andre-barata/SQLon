#!/bin/sh
# Build the SQL Server backend's dependencies as STATIC libraries for THIS
# machine's architecture, natively. This is what `make SQLO_STATIC_TDS=1`
# links on Linux: the resulting sqlon/headless binaries import only system
# libraries (EGL/X11/glibc/...), so they need no freetds or openssl packages
# installed - the Linux counterpart of what `make windows-tds` gets from
# tools/winbackend.sh.
#
#   sh tools/linuxbackend.sh [prefix]   default: $HOME/backend-builds/sqlon-linux-<arch>
#
# Both projects build natively (no cross-compile prefix anywhere - the CI
# Linux runners are native per arch, x64 and arm64 alike) and are left as .a
# archives:
#
#   <prefix>/ftds/include/sybdb.h        the DB-Library headers
#   <prefix>/ftds/lib/libsybdb.a         dblib + the TDS protocol core (one
#                                        convenience archive, as on Windows)
#   <prefix>/openssl/lib{,64}/libssl.a  TLS, for FreeTDS' encryption levels
#   <prefix>/openssl/lib{,64}/libcrypto.a
#
# The OpenSSL libdir is lib64 on x86_64 and lib on every other arch - the
# Makefile's link wildcards both, so neither release leg can link against a
# directory that does not exist.
#
# Versions are pinned so the link is reproducible: an unpinned "latest" turns a
# working build into a bisect. Same tarballs, same sha256 pins, same mirrors as
# tools/winbackend.sh - one backend, two hosts.
#
# Two deliberate choices carried over from the Windows script, both measured
# there rather than assumed here:
#
#   FreeTDS is configured with --disable-odbc: the console links DB-Library,
#   and the ODBC driver costs time and drags in a driver manager nobody uses.
#
#   OpenSSL is configured no-zlib: the mingw backend cannot see zlib at all,
#   and a Linux backend that silently linked -lz would differ from it (and add
#   a runtime library the Windows one does not carry).
#
# One difference the native build does NOT carry over: no nasm/no-asm dance.
# On mingw the host assembler cannot emit Windows objects, so OpenSSL's x86 asm
# needs nasm; on Linux the toolchain assembles OpenSSL's own asm (x86_64 and
# aarch64 alike) with no extra package.
#
# pkg-config cannot see a hand-built OpenSSL and FreeTDS asks pkg-config, so
# the flags are handed to it directly (OPENSSL_CFLAGS / OPENSSL_LIBS).

set -e

# Default follows the Makefile's LBTDS: one name per arch, under the same
# backend-builds tree as the Windows one.
PREFIX=${1:-$HOME/backend-builds/sqlon-linux-$(uname -m)}
# Algorithm families this program can never negotiate, off by default - the
# same list the Windows backend uses, for the same reason (measured there:
# 6,321,152 -> 5,855,744 bytes on the shipped .exe). The guard is the live
# tier, not the size: 2012 is the server that negotiates plain DHE and behaves
# identically trimmed and untrimmed. `OSSL_EXTRA=""` builds the full library
# again if a server ever needs a family this list drops.
# PE carries exception/unwind tables per function; the Windows build keeps them
# (measured: off removed the tables but grew .text - the trade was decided
# there). Linux keeps them for the same reason: a crash inside a TLS frame is
# worth more than the bytes. Set NOUWIND="-fno-asynchronous-unwind-tables
# -fno-unwind-tables" to rebuild without them.
NOUWIND=${NOUWIND-}
# BKCFLAGS goes to both libraries' compiles: the linker cannot re-optimise an
# object, so a flag that changes code must be set when the objects are made.
# -flto on both sides is measured on the Windows backend (.exe -351,232 bytes,
# -6.9%) and the Makefile reads the stamp below to put the same flag on the
# link. Set BKCFLAGS="" for the old build.
BKCFLAGS=${BKCFLAGS--flto}
# BKJOBS caps the library builds' parallelism. Default nproc, which is right
# until the machine is memory-limited: an LTO compile of OpenSSL at -j14 dies
# in the compiler, and a killed compiler reports itself as a truncated log
# line rather than a failure. Lower it when the box is tight.
BKJOBS=${BKJOBS-$(nproc)}
OSSL_EXTRA=${OSSL_EXTRA-no-aria no-bf no-camellia no-cast no-des no-mdc2 no-rc2 no-rc4 no-rc5 no-seed no-sm2 no-sm3 no-sm4 no-whirlpool no-rmd160 no-comp no-dtls no-psk no-srp no-ts no-cmp no-ct no-siphash no-scrypt no-rfc3779}
# CC is handed to FreeTDS' configure explicitly and ONLY there - the same
# lesson as the Windows script, which had to name the cross compiler for the
# same reason: `make` exports its own CC into the recipe, and a build system
# that silently takes a different compiler than the one tested is how a
# "working build turned into a bisect" starts. Natively the exported CC is
# the right one; naming it keeps the two scripts saying the same thing.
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
    tar xzf "$DL/openssl-$OPENSSL.tar.gz" -C "$DL"
    cd "$DL/openssl-$OPENSSL"
    # No Configure target: OpenSSL picks the host's own (linux-x86_64,
    # linux-aarch64, ...) - a native build, and the reason one script serves
    # both release legs. no-shared is what produces the static libraries;
    # no-zlib keeps the library identical to the mingw one, which has no zlib
    # to find. The trim list (OSSL_EXTRA) and the unwind decision are the
    # Windows backend's, carried over unchanged.
    perl Configure \
        --prefix="$OSPREFIX" --openssldir="$OSPREFIX/ssl" \
        no-shared no-tests no-dso no-engine no-ui-console no-zlib $OSSL_EXTRA \
        $NOUWIND $BKCFLAGS
    make -j"$BKJOBS" > /dev/null
    make install_sw > /dev/null
fi
# lib64 on x86_64, lib everywhere else - check both, like the Windows script.
ls "$OSPREFIX"/lib64/libssl.a "$OSPREFIX"/lib64/libcrypto.a 2>/dev/null \
    || ls "$OSPREFIX"/lib/libssl.a "$OSPREFIX"/lib/libcrypto.a
echo "OpenSSL static libraries for Linux: ok"

# ------------------------------------------------------------------ FreeTDS ----
FTPREFIX=$PREFIX/ftds
if [ ! -f "$FTPREFIX/lib/libsybdb.a" ]; then
    # One mirror, verified above: the immutable GitHub release asset. tar -j
    # needs bzip2, which ships in the ubuntu-24.04 CI image (and most dev
    # boxes); the script's own `have` checks above are for the compiler and
    # perl, not for this.
    fetch "freetds-$FREETDS.tar.bz2" \
        "$FREETDS_SHA256" "https://github.com/FreeTDS/freetds/releases/download/v$FREETDS/freetds-$FREETDS.tar.bz2"
    rm -rf "$DL/freetds-$FREETDS"
    tar xjf "$DL/freetds-$FREETDS.tar.bz2" -C "$DL"
    SRC=$DL/freetds-$FREETDS
    [ -d "$SRC" ] || { echo "unpack produced no $SRC; dl holds: $(ls "$DL")"; exit 1; }
    cd "$SRC"
    OSSSL_LIBDIR=$OSPREFIX/lib64
    [ -d "$OSSSL_LIBDIR" ] || OSSSL_LIBDIR=$OSPREFIX/lib
    # CC is named here for the same reason as in the Windows script: `make
    # linuxbackend` exports the Makefile's CC into the recipe, and configure
    # must take exactly that compiler, not whatever it would otherwise probe
    # for. Natively the exported CC is the right one, so this is belt and
    # braces - but the Windows script's lesson is that a configure which
    # silently picks a different compiler reads like a broken tree.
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
    echo "FreeTDS for Linux: TLS compiled in (HAVE_OPENSSL 1)"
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
# What the Linux link takes from this tree: the archive and the header
# dat_db.h includes (the Makefile compiles with -I$(LBTDS)/ftds/include). A
# missing one reads as a cryptic link step later, so it is checked here, on
# both the fresh-build and the reuse path. No TLS re-check: the guard is the
# post-configure grep in the build block above, and a reused library only
# reaches this point with a matching stamp - it passed that guard when built.
ls "$FTPREFIX/lib/libsybdb.a" "$FTPREFIX/include/sybdb.h" > /dev/null
printf '%s\n' "$BKCFLAGS" > "$STAMP"
echo "libsybdb.a for Linux: ok"
echo
echo "built under $PREFIX"
echo "  FreeTDS  $FTPREFIX"
echo "  OpenSSL  $OSPREFIX"
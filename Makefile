# SQLon - build
#
#   make test          unit tests (native)
#   make asan          the same tests under AddressSanitizer + UBSan + leaks
#   make check-shaders the GLSL/HLSL twin linter (structure gate; the compile
#                      half is tools/gen_dxbc_local.py)
#   make shots         the scripted UI session, PNGs + hashes
#   make session       the same session compared against test/shots.sha
#   make session-update  record a new baseline (only on purpose)
#   make session-asan  the session under ASan/UBSan, pixels compared too
#   make headless      the scripted UI driver binary
#   make sqlon          the desktop GUI binary on Linux (build/linux-x64/sqlon) - the
#                       same main_desktop.c the Windows exe links, on X11 + EGL
#   make sqlon-mac      the desktop GUI binary on macOS (build/macos-<arch>/sqlon) -
#                       the same main_desktop.c on RGFW's Cocoa/NSOpenGL path
#                       (__APPLE__ selects it; no EGL, no X11). Phase 1 of the
#                       port; CI builds it on the macOS arm64 runner (no public
#                       Intel macOS runner exists). With SQLO_STATIC_TDS=<prefix>
#                       it links the static backend tools/osxbackend.sh builds
#                       (the macOS counterpart of SQLO_STATIC_TDS on Linux) and
#                       lands in the same triple directory, as sqlon-tds.
#   make headless-mac   the same scripted UI driver on the Cocoa path (hidden
#                       window + FBO; the pixel baselines are a later phase) -
#                       it exists so CI compile-checks the macOS headless path,
#                       and takes the same SQLO_STATIC_TDS switch.
#   make tds-headless  the same driver with the SQL Server backend
#   make sqltest       the live SQL Server tier (test/sqlserver/run.sh)
#   make linuxbackend  build the native STATIC FreeTDS + OpenSSL backend
#                      (tools/linuxbackend.sh, ~10 min one-time) that
#                      SQLO_STATIC_TDS links into sqlon/headless
#   make macbackend    the same one-time backend build for macOS
#                      (tools/osxbackend.sh) that SQLO_STATIC_TDS links into
#                      sqlon-mac/headless-mac
#   make windows-tds   SQLon.exe (cross compiled with mingw-w64, static, SQL
#                      Server backend linked in) - the ONE Windows exe. Renders
#                      with Direct3D 11 (the d3d11.dll and dxgi.dll every Windows
#                      since Vista carries, WARP as the built-in software
#                      fallback); `make SQLO_GPU_GL=1 windows-tds` keeps the
#                      OpenGL path as the escape hatch.
#   make checkwin      assert what the .exe carries: icon, manifest, version info,
#                      and that nothing outside the system DLL set is imported
#   make checkwin-self corrupt a copy in memory and require the checks to go red
#   make checkldd      assert the static-TDS sqlon/headless carry no FreeTDS/
#                      OpenSSL shared library (ldd gate; SQLO_STATIC_TDS=1 form)
#   make checkldd-mac  the same gate on macOS, asked with otool -L instead of
#                      ldd - run it on the machine that built the binaries
#   make resources     regenerate libs/engine/ng_res_data.h from res/ (fonts, icons)
#   make clean
#
# The render path deliberately contains no allocator calls, so every test is
# also built with ASan to prove it (see the asan target).
#
# LAYOUT: every binary lands in build/<os>-<arch>/ for its target triple -
# linux-x64, linux-arm64, win-x64, win-arm64, macos-x64, macos-arm64. The
# triple is auto-detected from the host (uname); TRIPLE= overrides it for
# cross builds. Inside a triple directory the kinds are sqlon (the desktop
# app) and headless (the scripted driver), both static as they are linked
# today; variants are suffixed artifacts of the same name (headless-tds and
# sqlon-tds under SQLO_TDS=1; the asan_* suites and the rows-100 test_rows
# carry the markers they always did). Tests and shots live under the host
# triple directory. A triple whose toolchain this host lacks fails with a
# clear message instead of building silently against the wrong toolchain.

# ------------------------------------------------------------- toolchain ----
# LTO spans the whole program - our code, the SQLite amalgamation, both library
# archives - in one link, folding the text engine into its callers and dropping
# the SQLite no query path reaches. One toolchain is built and tested (gcc with
# bfd). LTO is off by default, a decision with numbers under it - same source,
# gcc 15.3, unstripped, at the tab-strip commit:
#
#   make            1,101,384 B Linux    2,276,245 B Windows   (.text 910 KB)
#   make SQLO_LTO=1 1,091,048 B (-10.1 KB)  2,269,970 B (-6.1 KB)  (.text 896 KB)
#
# Ten kilobytes and six, for a link 14-17 s longer and a flag flip that
# invalidates every object. The development build skips it; the shipping one
# takes it. The stamp files ($(CCSTAMP), $(WINSTAMP)) name the LTO flag, so
# flipping it invalidates the whole object set - cheaper than a link that
# quietly mixes objects two ways.
export CC
ifeq ($(origin CC),default)
CC       := gcc
endif
CSTD     ?= -std=gnu11
OPT      ?= -O2
WARN     := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
            -Wpointer-arith -Wwrite-strings -Wno-unused-parameter

# Which warnings exist depends on the compiler: -Wformat-truncation and
# -Wmaybe-uninitialized only exist in GCC, so they are added rather than probed.
#   -Wno-format-truncation: UI labels are truncated on purpose (snprintf is safe)
#   -Wno-maybe-uninitialized: RGFW builds RGFW_event as a union - each emitter
#     writes one member and the push helper reads the shared type field, which
#     GCC's inliner calls uninitialised. Upstream noise, silenced only where RGFW
#     is compiled in.
CCVER    := $(shell $(CC) --version 2>/dev/null | head -1)
SQLO_LTO ?= 0
WARN     += -Wno-format-truncation
RGFWWARN := -Wno-maybe-uninitialized
LTO      ?= $(if $(filter 1,$(SQLO_LTO)),-flto,)
INC      := -Isrc -Ilibs/engine -Ilibs/data -Ilibs/ui -isystem third_party \
            -isystem third_party/sqlite   # sqlite3.h is found by name, not by relative path
# vendor headers: no warnings from them
DEFS     := -DDAT_WITH_SQLITE
LDLIBS   := -lm -lpthread -ldl

# SQL Server support through FreeTDS' DB-Library: make SQLO_TDS=1
# (needs the freetds development package; the code is inert without the define)
TDSLIBS  := -lsybdb           # defined here: := expands immediately
# SQLO_STATIC_TDS=<prefix> instead links the backend from the STATIC libraries
# tools/linuxbackend.sh (Linux) or tools/osxbackend.sh (macOS) builds for THIS
# machine natively: the Linux counterpart of the winbackend/windows-tds pair,
# so the shipped binaries need no freetds or openssl packages installed. It
# implies SQLO_TDS=1 and lands in the same triple directory as -tds-suffixed
# artifacts (SUF below), the same isolation the dynamic TDS build uses. Pass the prefix path
# itself, as .github/workflows/release.yml does: `SQLO_STATIC_TDS=1` on the
# command line does NOT expand to the default here - a command-line variable
# outranks the makefile's own := assignment below, so the literal "1" would
# become the prefix. (Pre-existing; the release workflow never relied on it.)
# The default follows the host: Linux gets sqlon-linux-<arch> - the same string
# this has always expanded to - and macOS gets sqlon-mac-<arch>, the prefix
# tools/osxbackend.sh builds by default.
LBOS    := $(if $(filter Darwin,$(shell uname -s)),mac,linux)
LBTDS ?= $(HOME)/backend-builds/sqlon-$(LBOS)-$(shell uname -m)
ifeq ($(SQLO_STATIC_TDS),1)
SQLO_STATIC_TDS := $(LBTDS)
endif
ifneq ($(SQLO_STATIC_TDS),)
LBTDS    := $(SQLO_STATIC_TDS)
SQLO_TDS := 1
endif
ifeq ($(SQLO_TDS),1)
DEFS   += -DDAT_WITH_TDS
ifeq ($(SQLO_STATIC_TDS),)
LDLIBS += $(TDSLIBS)
else
# The static link: three archives in dependency order (libsybdb first, then
# the TLS/crypto libraries it calls into), then the system libraries that
# resolve what is left. The archives come BEFORE -lm/-lpthread/-ldl because
# the linker resolves a static archive's undefined symbols against the
# libraries that FOLLOW it on the line only.
# OpenSSL installs into lib64 on x86_64 and into lib on every other arch -
# wildcard, not a hardcoded name, or the arm64 leg links against a directory
# that does not exist.
LBOSSLLIB := $(if $(wildcard $(LBTDS)/openssl/lib64/libssl.a),$(LBTDS)/openssl/lib64,$(LBTDS)/openssl/lib)
# TDSLIBS is self-contained (archives + system libs): the sqlsrv_* drivers
# link with TDSLIBS alone, and sqlon/headless get the same set through LDLIBS.
TDSLIBS  := $(LBTDS)/ftds/lib/libsybdb.a $(LBOSSLLIB)/libssl.a $(LBOSSLLIB)/libcrypto.a -lm -lpthread -ldl
LDLIBS   := $(TDSLIBS)
INC      += -I$(LBTDS)/ftds/include -I$(LBTDS)/openssl/include
# The backend's flags, read back from the stamp tools/linuxbackend.sh writes:
# an archive compiled with -flto is GCC bitcode, and the link AND every object
# that joins it must carry the same flag - the same contract as the Windows
# WINBKFLAGS/WINLTO pair. This wins even over SQLO_LTO=0, because a non-LTO
# link against LTO archives does not work at all.
LBBKFLAGS = $(shell cat $(LBTDS)/bkcflags 2>/dev/null)
ifneq ($(filter -flto,$(LBBKFLAGS)),)
LTO := -flto
endif
endif
endif

GLLIBS   := -lEGL -lX11 -lXrandr -lXi

# ------------------------------------------------------------- the triple ----
# One directory per target triple: build/<os>-<arch>/ - linux-x64, linux-arm64,
# win-x64, win-arm64, macos-x64, macos-arm64. The default triple is the host's,
# detected from uname; TRIPLE= overrides it for cross builds.
HOSTOS   := $(shell uname -s | tr 'A-Z' 'a-z')
ifeq ($(HOSTOS),darwin)
HOSTOS   := macos
else
ifneq ($(findstring mingw,$(HOSTOS)),)
HOSTOS   := win
else
ifneq ($(findstring msys,$(HOSTOS)),)
HOSTOS   := win
endif
endif
endif
HOSTARCH := $(shell uname -m)
HOSTARCH := $(if $(filter x86_64 amd64,$(HOSTARCH)),x64,$(if $(filter aarch64 arm64,$(HOSTARCH)),arm64,$(HOSTARCH)))
HOSTTRIPLE := $(HOSTOS)-$(HOSTARCH)
TRIPLE ?= $(HOSTTRIPLE)
# A triple this host's toolchain cannot build fails HERE, with the reason, not
# at a link error minutes in - the silent wrong-toolchain build is the trap.
# The cross triples are win-x64 and win-arm64 (the mingw-w64 toolchain compiles
# for both from any host; win-arm64 needs an aarch64-w64-mingw32 compiler on
# PATH - llvm-mingw, see tools/winbackend.sh); every other triple is native and
# must match the host.
ifneq ($(TRIPLE),$(filter $(TRIPLE),$(HOSTTRIPLE) win-x64 win-arm64))
$(error TRIPLE=$(TRIPLE) is not buildable on this $(HOSTTRIPLE) host: only the host triple and the cross triples win-x64 / win-arm64 are available here - a missing toolchain fails on purpose, not silently)
endif
BUILD    := build/$(TRIPLE)
# The Windows cross target: x64 (the default, the proven path) or arm64
# (TRIPLE=win-arm64, or WINT=arm64 directly). Everything the Windows build
# names - build directory, compiler, windres, strip, backend tree - follows it,
# so the two triples sit side by side (build/win-x64, build/win-arm64) and
# never share an object, a stamp, or a dependency tree.
WINT      ?= $(if $(filter win-arm64,$(TRIPLE)),arm64,x64)
WINTRIPLE := $(if $(filter arm64,$(WINT)),aarch64-w64-mingw32,x86_64-w64-mingw32)
WINCC     ?= $(WINTRIPLE)-gcc
WINDRES   ?= $(WINTRIPLE)-windres
# The link strips with WINSTRIPFLAG (-s) rather than a post-link strip, so
# WINSTRIP names the triple's strip for the scripts and workflows that want one.
WINSTRIP  ?= $(WINTRIPLE)-strip
# The Windows build directory: the win-<WINT> triple whatever the host is - the
# mingw cross toolchain produces its binaries from any host, and the .exe is a
# Windows artifact even when `make windows-tds` runs on a linux host.
# Defined up here because rules above the Windows section (checkwin) name it
# as a prerequisite, and make expands prerequisites when it reads the rule.
WINBUILD ?= build/win-$(WINT)
# The TDS suffix: SQLO_TDS=1 (which SQLO_STATIC_TDS implies) suffices every
# generic object, archive and app binary with -tds, so one triple directory
# holds both configurations side by side - objects are only interchangeable
# within one configuration and stamp, and a shared name across the two would
# be the stale-binary trap the old build-tds/ directory existed to avoid.
SUF      := $(if $(SQLO_TDS),-tds,)
# Intermediate generated files every configuration wants the same copy of. Not
# under $(BUILD): a generated file feeding a *tracked* source (libs/engine/
# ng_res_data.h) must not be rebuilt by whichever configuration ran last.
GEN      := gen

# Objects are interchangeable only if compiler and LTO level match; the stamp
# names both (compiler version + LTO flag), so either change makes every object
# stale on its own, with no manual clean.
CCSTAMP  := $(BUILD)/.cc$(SUF)-$(shell printf '%s|%s' "$(CCVER)" "$(LTO)" | tr -c 'A-Za-z0-9.-' '_')
$(CCSTAMP): | dirs
	@rm -f $(BUILD)/.cc*
	@touch $@

OBJ      := $(BUILD)/sqlite3$(SUF).o
# stub_gpu.o is compiled with $(CFLAGS), so it carries $(DEFS) and needs the
# same -tds copy as everything else the TDS configuration links.
STUBGPU  := $(BUILD)/stub_gpu$(SUF).o

CFLAGS   := $(CSTD) $(OPT) $(WARN) $(INC) $(DEFS) $(LTO) -MMD -MP
LDFLAGS  :=
ASANF    := $(CSTD) -O1 -g -Wall -Wextra -Wshadow $(INC) $(DEFS) \
            -fsanitize=address,undefined -fno-omit-frame-pointer \
            -fsanitize-recover=address -fno-sanitize-recover=all

# ------------------------------------------------------------------- size ---
# The shipping binaries are not built at -O2, and the resources they carry are not
# the files in res/ (a -O2 build once spent 0.84 MB of .rodata on four fonts, two
# unused, all stored byte for byte). What the flags buy, on the Linux binary
# (stripped):
#   -O2, four raw fonts                 2.50 MB
#   + -Os, --gc-sections, no unwind     1.24 MB   (SQLite 1.06 MB of .text -> 0.59 MB)
#   + subset and deflated fonts         0.93 MB Linux, 1.43 MB Windows (stripped,
#                                       no LTO - the SQLite-only build; what ships
#                                       on Windows is the static-TDS exe, ~4.77 MB
#                                       stripped, see DOC.md "Binary size")
# With LTO as the only variable it is the last 10.1 KB of 1.10 MB on Linux, 6.1 KB
# of 2.28 MB on Windows. -Os costs about 2% of the frame time under llvmpipe
# (0.699 vs 0.686 ms/frame over 120 frames); full LTO gives some back (0.696
# without it). Section splitting lets the linker drop what nothing reaches; the
# unwind tables go because there is no C++ exception handling (ASan builds keep
# them). Every step leaves all 184 screenshot hashes identical.
# -no-pie would save 48 KB by deleting the relocation table, at the cost of ASLR,
# so it is not on by default. -ffunction-sections stays: it is what lets
# --gc-sections drop code, and costs nothing. -fdata-sections is off - a PE thing:
# on COFF a large zero-initialised static goes into file-resident `.data$NAME`
# instead of `.bss`. On ELF the flag pair is byte-identical either way.
SIZEOPT  := -Os -fno-asynchronous-unwind-tables -fno-unwind-tables \
            -ffunction-sections -fno-ident
SIZELDF  := -Wl,--gc-sections -Wl,--as-needed -Wl,--build-id=none
# --gc-sections because SIZEOPT splits every function into its own section; -s
# because the symbol table is 3.2 MB of the download. `make SQLO_DBG=1 windows-tds`
# keeps symbols: a stripped binary answers 0 for every symbol question.
WINSTRIPFLAG ?= $(if $(filter 1,$(SQLO_DBG)),,-s)
WINLDF   := -Wl,--gc-sections $(WINSTRIPFLAG)

# sqlite's feature set is fixed here so the .o and the header always agree. It is
# compiled once, shared with the test binaries: no render-path code, and trimming
# further is worth only ~10 KB after -Os and --gc-sections.
SQLITE_OPT := $(SIZEOPT)
SQLITE_CFLAGS := $(SQLITE_OPT) $(LTO) -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_DEPRECATED \
                 -DSQLITE_THREADSAFE=1 -DSQLITE_DEFAULT_MEMSTATUS=0

# test sources: each is a standalone program with its own main().
# test_argv_win.c is excluded: it is the Windows half of the argument path
# (ANSI code page -> UTF-8). On POSIX there is no conversion to exercise and
# the program takes no arguments, so a native build can never fail - it only
# prints argv[0] and exits 0. checkwin builds the same source for wine, where
# it is run with an accented filename and has real assertions (see DOC.md).
TEST_SRC := $(filter-out test/test_argv_win.c,$(wildcard test/test_*.c))
TEST_BIN := $(patsubst test/%.c,$(BUILD)/%$(SUF),$(TEST_SRC))
ASAN_BIN := $(patsubst test/%.c,$(BUILD)/asan_%,$(TEST_SRC))

.PHONY: all test asan dirs resources deadcode-check check-shaders atlas headless sqlon shots session \
         session-update session-asan opttheme tds-headless sqltest checkwin checkwin-self \
         winncprobe test-winhit-win \
         windows-tds winbackend winbackend-arm64 linuxbackend macbackend checkldd checkldd-mac \
         sqlon-mac headless-mac clean
.SUFFIXES:

all: test

# The session batteries run with $(BUILD) (or a variant folder under it) as
# cwd and spell their scripts `../test/scripts/...` - and those strings are in
# the arguments the argument-run asserts and, through them, in the pixels. The
# shape must not change, so two symlinks keep it resolving: one at
# $(BUILD)/test for the variant folders (cd $(BUILD)/r-asan && ../test), and
# one beside $(BUILD) for the plain runs (cd $(BUILD) && ../test).
dirs:
	@mkdir -p $(BUILD) $(BUILD)/r-asan
	@ln -sfn ../../test $(BUILD)/test
	@ln -sfn ../test $(BUILD)/../test

# ---------------------------------------------------------------- resources -
# fonts are vendored in res/; the icon sheet is drawn by tools/mkicons.py so a
# new icon is a python function, never a binary file in git.
# Before embedding, a face is subset to the codepoints ng_ranges_common in
# libs/engine/ng_text.h actually bakes (JetBrainsMono: 1,743 glyphs, 360 ever
# rasterized) and stored deflated. test/test_atlas.c rasterizes every baked
# codepoint from the finished binary and hashes it against test/atlas.sha, so a
# subset that moved a pixel - or a dropped hinting table - fails `make test`
# rather than quietly printing different text.
FONT_IN  := res/opensans_regular.ttf res/JetBrainsMono-Regular.ttf
FONT_SUB := $(patsubst res/%,$(GEN)/fonts/%,$(FONT_IN))
$(GEN)/fonts/%.ttf: res/%.ttf libs/engine/ng_text.h | dirs
	@mkdir -p $(GEN)/fonts
	python3 tools/mksubset.py $(GEN)/fonts $<

# The icon sheet is generated but lives in res/, not the build tree: one file,
# one generator (tools/mkicons.py), and the bytes that go into ng_res_data.h are
# the bytes that were looked at.
res/icon16.png: tools/mkicons.py
	python3 tools/mkicons.py $@

# The same 50 shapes on a 32 px grid. Fonts bake at the size the display says a
# pixel is; a PNG sheet cannot, so the 2x display gets the sheet drawn at its
# final size instead of stretching the 16 px one. Same generator, one flag:
# shapes are written on the 16 grid and re-expressed by scaled(), which rounds
# stroke widths so 2x edges stay on whole pixels.
res/icon32.png: tools/mkicons.py
	python3 tools/mkicons.py $@ --cell=32

# The titlebar's app icon: the mark composited in full colour - the .ico's own
# picture - at the size the titlebar draws it (NG_TITLE_ICON_SZ logical units,
# 1:1 on a 1x display) and one step up for the 1.5x+ displays that minify it
# back down. Premultiplied RGBA, one cell each, its own texture: the sheet's
# cells are coverage and uniform in size, and both rasters are sampled NEAREST,
# so a 16 px cell stretched to 24 units is blocky and a 32 px cell minified to
# 24 aliases. Same generator, same contours as the .ico.
res/logo24.png res/logo48.png: tools/mkicons.py
	python3 tools/mkicons.py --logos=res

# the order here is the order of ng_res_id in libs/engine/ng_res.h
RES_EMBED := $(FONT_SUB) res/icon16.png res/icon32.png res/logo24.png res/logo48.png
libs/engine/ng_res_data.h: tools/bin2c.py $(RES_EMBED) libs/engine/ng_text.h | dirs
	python3 tools/bin2c.py $@ $(RES_EMBED)

resources: libs/engine/ng_res_data.h res/sqlon.ico

# ------------------------------------------------------------------- sqlite -
$(BUILD)/sqlite3$(SUF).o: third_party/sqlite/sqlite3.c third_party/sqlite/sqlite3.h $(CCSTAMP) | dirs
	$(CC) $(SQLITE_CFLAGS) -c $< -o $@

# --------------------------------------------------------------------- libs ---
# Three static libraries, one per layer, each one translation unit: engine
# (libs/engine/engine.c defines the NG_*_IMPL gates once), UI toolkit
# (libs/ui/ui.c), and data (libs/data/data.c defines the five DAT_*_IMPL gates
# once - the same shape as engine.c). The app and screenshot driver link all
# three; nothing in libs/ reaches into src/. See libs/*/README.md.
# Tests keep their self-contained shape: gate-defining suites compile their own
# copy and link stub_gpu.o, never libengine.a (two copies of one symbol is the
# thing this layout must not produce). libdata.a is safe for every suite: its
# one member is pulled in only when a TU needs a dat_ symbol, nothing in it is
# defined by the tests themselves, and every suite links sqlite3.o ($(OBJ))
# with it, so the member's backend references resolve.
LIBENGINE := $(BUILD)/libengine$(SUF).a
LIBDATA   := $(BUILD)/libdata$(SUF).a
LIBUI     := $(BUILD)/libui$(SUF).a
ENGINE_HDR := $(wildcard libs/engine/*.h)
DATA_HDR   := $(wildcard libs/data/*.h)
UI_HDR     := $(wildcard libs/ui/*.h)
LIB_HDR    := $(ENGINE_HDR) $(DATA_HDR) $(UI_HDR)
DATA_OBJ   := $(BUILD)/data$(SUF).o

# The same three archives as the Linux build, cross compiled: the .exe links the
# app TU plus these. The TDS copies take -DDAT_WITH_TDS and the backend's
# headers. Defined here, before the rules that name them as prerequisites: make
# expands prerequisites when it reads them. checkwin sits above the Windows
# section and links WINLIBDATA into the test binaries, so it has to be defined
# by then - the same reason WINBUILD is defined at the top of the file.
WINLIBENGINE   := $(WINBUILD)/win_engine.o
WINLIBDATA     := $(WINBUILD)/win_data.o
WINLIBTDSDATA  := $(WINBUILD)/win_tds_data.o
WINLIBUI       := $(WINBUILD)/win_ui.o

$(BUILD)/engine$(SUF).o: libs/engine/engine.c $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(CFLAGS) -c libs/engine/engine.c -o $@

$(BUILD)/data$(SUF).o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(CFLAGS) -c $< -o $@

# The ui archive compiles against the engine's headers as much as its own -
# ui_seg.h and ui_viewmodel.h include ng_config.h - so the object rules carry
# ENGINE_HDR beside UI_HDR: the animated-transitions flag is one shared symbol
# now (extern in ng_config.h, defined once in the engine), and an object built
# against an older ng_config.h would silently keep its own fold-in of it - the
# pill would animate on a setting the app had already turned off.
$(BUILD)/ui$(SUF).o: libs/ui/ui.c $(UI_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(CFLAGS) -c libs/ui/ui.c -o $@

$(LIBENGINE): $(BUILD)/engine$(SUF).o | dirs
	ar rcs $@ $^

# rm first: ar rcs only adds or replaces, so a member this tree no longer
# builds (an older layout's data_*_impl.o) would survive inside the archive
# and collide with the new one at link.
$(LIBDATA): $(DATA_OBJ) | dirs
	@rm -f $@
	ar rcs $@ $^

$(LIBUI): $(BUILD)/ui$(SUF).o | dirs
	ar rcs $@ $^

# --------------------------------------------------------------- unit tests -
# The GLSL/HLSL byte-twin discipline, tool-enforced:
# ng_shaders.h and ng_shaders_dx11.h must stay token-identical modulo the
# registered dialect mappings in tools/check_shaders.py; the same pass checks
# the embedded DXBC blob's source sha256 and the uniform bindings. Structure
# only, no build - runs first so a broken twin fails the gate before the
# tests. The compile half of the local validation pair is gen_dxbc_local.py.
check-shaders:
	@python3 tools/check_shaders.py

test: dirs check-shaders $(TEST_BIN) deadcode-check
	@fail=0; for t in $(TEST_BIN); do \
	  printf '%-28s' "$$t"; ./$$t || fail=1; done; \
	  printf '%-28s' 'glyph rasterization'; \
	  ./$(BUILD)/test_atlas | grep '^DIGEST' | diff -q test/atlas.sha - >/dev/null \
	    && echo "unchanged" || { echo "DIGESTS CHANGED - re-record with the atlas target"; fail=1; }; \
	  [ $$fail -eq 0 ] && echo "all tests passed" || { echo "TESTS FAILED"; exit 1; }

# The named check `make test` runs: which functions in src/ does nothing call?
# The compiler cannot say: modules are headers, so unused helpers carry
# NG_MAYBE_UNUSED - the attribute that makes the layout work silences the
# warning that would have caught this. Silent when the answer is "none".
deadcode-check:
	@python3 tools/deadcode.py > /dev/null \
	  && { printf '%-28s' 'dead code'; echo "none"; } \
	  || { echo "dead code found - run 'python3 tools/deadcode.py' to see"; exit 1; }

# the glyph digests as they are now, next to the recorded ones
atlas: dirs $(BUILD)/test_atlas
	@./$(BUILD)/test_atlas
	@echo recorded:; sed 's/^/  /' test/atlas.sha

# stub_gpu.o provides the (never called) GPU entry points so tests that use the
# CPU half of the text engine link without a GL context
$(STUBGPU): test/stub_gpu.c $(APP_HDR) $(LIB_HDR) | dirs
	$(CC) $(CFLAGS) -c $< -o $@

# Modules are header-only, so tests recompile whenever a header changes -
# depending on objects alone leaves stale binaries. libdata.a is on every link
# line: suites needing the data layer get it from the archive; gate-defining
# suites simply never pull a member in.
$(BUILD)/test_%$(SUF): test/test_%.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(LIBDATA) $(STUBGPU) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $< $(OBJ) $(LIBDATA) $(STUBGPU) -o $@ $(LDFLAGS) $(LDLIBS)

# The default result cap (100000) is far too high to test the wall; this suite
# names its own (100) and checks a refused row's shape. The cap is compiled into
# data.c, so the suite gets its own copy of the data member, listed ahead of the
# archive so the archive has no reason to pull its own data.o in.
$(BUILD)/data_rows$(SUF).o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(CFLAGS) -DNG_MAX_RESULT_ROWS=100 -c $< -o $@
$(BUILD)/test_rows$(SUF): test/test_rows.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(BUILD)/data_rows$(SUF).o $(LIBDATA) $(STUBGPU) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) -DNG_MAX_RESULT_ROWS=100 $< $(OBJ) $(BUILD)/data_rows$(SUF).o $(LIBDATA) $(STUBGPU) -o $@ $(LDFLAGS) $(LDLIBS)

# The live connection slots are the application layer's (src/ui_conn.h, inside
# ui.h's one translation unit), so this suite includes ui.h the way the headless
# harness does - and links the engine and UI archives with it, which the generic
# rule above links neither of. The engine archive defines every engine gate in
# its own engine.o, so this suite does not also link stub_gpu.o: whenever the
# compiled action switch references an engine symbol (the find-button bound test
# does), engine.o is pulled in and its GPU entry points would collide with the
# stub's.
$(BUILD)/test_live$(SUF): test/test_live.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $< $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

# ui_resize is the split logic, and it lives in ui.h's one translation unit, so
# this suite includes ui.h and links the engine and UI archives the same way the
# live-slot suite does (the generic rule above links neither).
$(BUILD)/test_resize$(SUF): test/test_resize.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $< $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

# the window-geometry record (window.ini) and its parse/clamp half; the splits' floors
# are ui_resize's, so this suite links the engine and UI archives the way test_resize
# does (the generic rule above links neither).
$(BUILD)/test_window$(SUF): test/test_window.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $< $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

# ui_win_hit_at is the Win32 hit test's question to the UI's own geometry, and
# it answers off the real tree - ui_build's strip, the menu titles, the window
# buttons - so this suite builds the layout itself and links the engine and UI
# archives the way test_resize does (the generic rule above links neither).
$(BUILD)/test_winhit$(SUF): test/test_winhit.c $(LIB_HDR) $(wildcard src/*.h) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $< $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

asan: dirs $(ASAN_BIN)
	@fail=0; for t in $(ASAN_BIN); do \
	  printf '%-34s' "$$t"; \
	  ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 \
	  UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0 \
	  ./$$t || fail=1; done; \
	  [ $$fail -eq 0 ] && echo "all tests clean under ASan/UBSan" || { echo "ASAN/UBSAN FAILURES"; exit 1; }

# sqlite3.c compiled once for the sanitizer suites: nine suites used to each
# recompile the amalgamation under ASan - 225 s of a 249 s `make asan`. The
# amalgamation takes $(ASANF) and none of $(SQLITE_CFLAGS): the -DSQLITE_*
# switches configure the shipping binary, and the suites should run the engine
# as it comes. $(CCSTAMP) is a prerequisite so a compiler change cannot leave a
# stale sqlite; $(ASANF) is not, so if the sanitizer flags change, delete
# asan_*.o by hand.
$(BUILD)/asan_sqlite3.o: third_party/sqlite/sqlite3.c third_party/sqlite/sqlite3.h $(CCSTAMP) | dirs
	$(CC) $(ASANF) -c $< -o $@
$(BUILD)/asan_stub_gpu.o: test/stub_gpu.c $(APP_HDR) $(LIB_HDR) libs/engine/ng_res_data.h $(CCSTAMP) | dirs
	$(CC) $(ASANF) -c $< -o $@

# The sanitizer build gets its own copies of the three archives, compiled with
# $(ASANF) like everything else it links: an asan_headless that linked the plain
# archives would run the data layer uninstrumented, and the session-asan run
# exists precisely to cover it.
$(BUILD)/asan_engine.o: libs/engine/engine.c $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(ASANF) -c libs/engine/engine.c -o $@
$(BUILD)/asan_data.o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(ASANF) -c $< -o $@
$(BUILD)/asan_ui.o: libs/ui/ui.c $(UI_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(ASANF) -c libs/ui/ui.c -o $@
ALIBENGINE := $(BUILD)/asan_libengine.a
ALIBDATA   := $(BUILD)/asan_libdata.a
ALIBUI     := $(BUILD)/asan_libui.a
$(ALIBENGINE): $(BUILD)/asan_engine.o | dirs
	ar rcs $@ $^
$(ALIBDATA): $(BUILD)/asan_data.o | dirs
	@rm -f $@
	ar rcs $@ $^
$(ALIBUI): $(BUILD)/asan_ui.o | dirs
	ar rcs $@ $^

$(BUILD)/asan_test_%: test/test_%.c $(LIB_HDR) $(wildcard src/*.h) libs/engine/ng_res_data.h \
                      $(BUILD)/asan_sqlite3.o $(BUILD)/asan_stub_gpu.o $(ALIBDATA) | dirs
	$(CC) $(ASANF) $< $(BUILD)/asan_sqlite3.o $(ALIBDATA) $(BUILD)/asan_stub_gpu.o -o $@ $(LDFLAGS) $(LDLIBS)

# the atlas baking allocates (and grows) buffers, so measure it under ASan too
$(BUILD)/asan_data_rows.o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(CCSTAMP) | dirs
	$(CC) $(ASANF) -DNG_MAX_RESULT_ROWS=100 -c $< -o $@
$(BUILD)/asan_test_rows: test/test_rows.c $(LIB_HDR) $(wildcard src/*.h) $(BUILD)/asan_sqlite3.o $(BUILD)/asan_stub_gpu.o $(BUILD)/asan_data_rows.o $(ALIBDATA) libs/engine/ng_res_data.h | dirs
	$(CC) $(ASANF) -DNG_MAX_RESULT_ROWS=100 $< $(BUILD)/asan_sqlite3.o $(BUILD)/asan_data_rows.o $(ALIBDATA) $(BUILD)/asan_stub_gpu.o -o $@ $(LDFLAGS) $(LDLIBS)

# the same suite under the sanitizers, with the same archives the sanitizer
# headless build links: the slots live in ui.h, and ui.h lives in the app layer
$(BUILD)/asan_test_live: test/test_live.c $(LIB_HDR) $(wildcard src/*.h) $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(ASANF) $< $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

$(BUILD)/asan_test_resize: test/test_resize.c $(LIB_HDR) $(wildcard src/*.h) $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(ASANF) $< $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

$(BUILD)/asan_test_window: test/test_window.c $(LIB_HDR) $(wildcard src/*.h) $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(ASANF) $< $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

# ui_win_hit_at is the Win32 hit test's question to the UI's own geometry, off
# the real tree, so this suite links the engine and UI archives the way the
# plain test_winhit rule and asan_test_live do (the generic pattern rule above
# links neither).
$(BUILD)/asan_test_winhit: test/test_winhit.c $(LIB_HDR) $(wildcard src/*.h) $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(ASANF) $< $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) -o $@ $(LDFLAGS) $(LDLIBS)

# -------------------------------------------------------------- gui targets -
# The application itself: main_desktop.c (RGFW window) is what the Windows exe
# links; main_headless.c drives the same UI code through scripted input events
# and writes PNG screenshots - the same code path as the desktop build.
APP_SRC := src/main_desktop.c
APP_HDR := $(wildcard src/*.h)

res/sqlon.ico: tools/mkico.py tools/mkicons.py | dirs
	python3 tools/mkico.py $@

# headless test driver: drives the real UI code through scripted input events
# and writes PNG screenshots - the same code path as the desktop build.
# The X11/EGL pair below builds on Linux hosts only; on macOS the same roles
# are headless-mac/sqlon-mac (the Cocoa section), and asking for them here
# fails with a message instead of a link error.
ifeq ($(HOSTOS),linux)
$(BUILD)/headless$(SUF): src/main_headless.c $(APP_HDR) $(LIB_HDR) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $(SIZEOPT) $(RGFWWARN) src/main_headless.c $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(SIZELDF) $(LDLIBS) $(GLLIBS)

headless: dirs $(BUILD)/headless$(SUF)

# The desktop GUI binary on Linux: the same main_desktop.c the Windows exe
# links (an RGFW window on EGL + X11 here), with the headless rule's shipping
# flags - SIZEOPT/SIZELDF, the same CCSTAMP-stamped library objects, the same
# link set. It lives in the host triple directory like every other binary of
# this configuration (.pi/skills/builds); `make SQLO_TDS=1 sqlon` and
# `make SQLO_STATIC_TDS=<prefix> sqlon` land beside it as sqlon-tds, through
# the same SUF switch the headless rule uses.
$(BUILD)/sqlon$(SUF): $(APP_SRC) $(APP_HDR) $(LIB_HDR) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) libs/engine/ng_res_data.h | dirs
	$(CC) $(CFLAGS) $(SIZEOPT) $(RGFWWARN) $(APP_SRC) $(OBJ) $(LIBENGINE) $(LIBDATA) $(LIBUI) -o $@ $(LDFLAGS) $(SIZELDF) $(LDLIBS) $(GLLIBS)

sqlon: dirs $(BUILD)/sqlon$(SUF)
else
headless:
	@echo "FAIL: headless (the X11/EGL scripted driver) builds on Linux hosts; this host is $(HOSTTRIPLE) - on macOS use headless-mac."
	@exit 1

sqlon:
	@echo "FAIL: sqlon (the X11/EGL desktop binary) builds on Linux hosts; this host is $(HOSTTRIPLE) - on macOS use sqlon-mac."
	@exit 1
endif

$(BUILD)/asan_headless: src/main_headless.c $(APP_HDR) $(LIB_HDR) libs/engine/ng_res_data.h \
                      $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) | dirs
	$(CC) $(ASANF) $(RGFWWARN) src/main_headless.c $(BUILD)/asan_sqlite3.o $(ALIBENGINE) $(ALIBDATA) $(ALIBUI) -o $@ $(LDFLAGS) $(LDLIBS) $(GLLIBS)

# The scripted UI session: menus, editing, the grid, resizing, completion,
# context menus and scroll bars. Every step renders the window and prints a hash
# of its pixels; test/shots.sha holds the recorded answers, so a change that
# moves a single pixel anywhere on screen fails the build instead of being
# noticed by eye a week later.
SHOTS   := test/shots.sha
# The scripts run in this order, into one folder; their shot lines concatenate
# into one baseline. Separate files are separate questions - the window and its
# widgets, then the files on disk - and a session that types a path leaves files
# behind, so the folder is deleted before the run.
SCRIPTS := test/scripts/session.script test/scripts/file.script test/scripts/pick.script \
           test/scripts/conn.script test/scripts/font.script test/scripts/mm.script \
           test/scripts/box.script test/scripts/res.script \
           test/scripts/grid.script test/scripts/strip.script \
           test/scripts/page.script test/scripts/drag.script test/scripts/go.script test/scripts/stmt.script test/scripts/msg.script test/scripts/tmpl.script \
           test/scripts/hud.script \
           test/scripts/links.script \
           test/scripts/offconn.script \
           test/scripts/treesel.script \
           test/scripts/tabsel.script \
           test/scripts/tabseldisc.script \
           test/scripts/freshstart.script \
           test/scripts/savestart.script \
           test/scripts/diskproof.script \
           test/scripts/connfile.script \
           test/scripts/sqltree.script \
           test/scripts/xcross.script \
           test/scripts/staledb.script \
           test/scripts/explorerux.script \
           test/scripts/treereveal.script \
           test/scripts/autotab.script \
           test/scripts/dpi.script \
           test/scripts/repl.script \
           test/scripts/closeall.script \
           test/scripts/combo.script test/scripts/comboanim.script test/scripts/cmbodiag.script \
           test/scripts/intelli.script \
           test/scripts/edsel.script \
           test/scripts/hotexit.script \
           test/scripts/modalcursor.script test/scripts/transoff.script

# Nine of these are Linux-battery-only - the Windows shot battery (tools/winshots.sh)
# and the VM battery (tools/winsmoke.py + test/scripts/domains.json) do not replay
# them, each for its own reason: combo/comboanim/edsel's shots are Linux-GL-specific
# (absent from shots-win-d3d11.sha), hotexit runs through its own restart tier
# (hotexit_restart below, plus the hotexit1/2 pair) rather than as a standalone
# replay, intelli/treereveal are assertion-only walks - the completion popup's
# pixels are session.script's (in both batteries) and the reveal's settled pixels
# are the ones the existing shots certify - and modalcursor/transoff/cmbodiag are
# the transitions-tier walks: the cursor over a dialog's controls, the off-state
# frame comparison whose expectpix reads this run's own shotq frames, and the
# combobox reveal's per-frame q against the desktop gate's verdict (the tier
# comboanim belongs to). staledb.script is assertion-only too, and does run on
# both Windows batteries.

# Where a script run keeps its saved connections. Every run gets its own folder,
# emptied first: the connect dialog draws a list, so reading the developer's real
# connections would draw someone else's servers, and writing would leave test
# databases in the list used tomorrow. conn.script wants rows already there, and
# savestart.script asserts the launch state a seeded folder produces, so their
# folders are seeded from the fixture beside the script; tabseldisc.script walks a
# tab back to a saved connection that is shut, which needs the saved row to exist;
# every other script, and freshstart.script and diskproof.script in particular, run
# on an empty folder.
CONNDIR := conncfg
seedconn = rm -rf $(CONNDIR) && mkdir -p $(CONNDIR) && \
  case "$(1)" in *conn.script|*savestart.script|*treesel.script|*tabseldisc.script) cp ../test/conn/connections.ini $(CONNDIR)/connections.ini;; esac;

# The startup run: files as arguments rather than script commands - an argument
# is read before the window exists, and on Windows arrives in the ANSI code page
# unless converted (sqlo_host_argv); nothing in a script can exercise that. The
# e-acute is octal bytes so the name's bytes cannot be changed by this file's or
# the terminal's encoding. $(4) is the run's environment: the ASan session must
# pass its sanitizer options here too, or a run that forgot them - and reads as
# an app defect - misses the leaks the suppression file forgives.
# The run's database is made before any script runs - by the session's own seed
# step, with the binary under test (see run_session below): seeddb.script makes
# the sample tables in files/seed.db, and the argument run opens the same file the
# way a person's session starts from a saved place. args_run only spells the
# argument run; the seed belongs to the session that every variant shares.
args_run = ca="caf$$(printf '\303\251').sql"; \
    mkdir -p args; \
    printf 'SELECT * FROM Person;\n' > "args/$$ca"; \
    rm -rf $(CONNDIR); mkdir -p $(CONNDIR); \
    SQLO_CONFIG_DIR=$(CONNDIR) $(4) xvfb-run -a -s "-screen 0 1280x800x24" $(1) --db files/seed.db --script ../test/scripts/args.script \
      --out $(2) ../test/args/seed.sql "args/$$ca" ../test/args/seed.sql args/nope.sql args \
      > run_args.out 2>> $(5); rc=$$?; \
    grep '^shot' run_args.out >> $(3); \
    if [ $$rc -ne 0 ]; then \
      echo "FAIL the argument run exited $$rc after $$(grep -c '^shot' run_args.out) screenshots"; \
      grep -v '^{' run_args.out | tail -4; rm -f run_args.out; exit 1; fi; \
    if ! grep -q '^shot' run_args.out; then \
      echo "FAIL the argument run drew no screenshots - it did not start, or it died"; \
      echo "     before the first one; the baseline would then be short by five and"; \
      echo "     only the count would say so"; grep '^FAIL' run_args.out; \
      rm -f run_args.out; exit 1; fi; \
    if grep -q '^FAIL' run_args.out; then grep '^FAIL' run_args.out; rm -f run_args.out; exit 1; fi; \
    rm -f run_args.out

# the sanitizer options, spelled once
ASANENV := ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 \
           LSAN_OPTIONS=suppressions=../test/lsan.supp \
           UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0

# The scripts and the argument run, spelled once - per-variant copies once
# drifted: the ASan argument run lost $(ASANENV), exited 1 with empty stdout and
# a baseline five shots short (only the count would have said so); the loop
# ignored exit status, so a part-way death (nine shots of eighty-three) left a
# short baseline. Exit status is checked now, naming the script and how far it got.
#
#   $(1) binary, as the run's working directory sees it
#   $(2) folder the PNGs go in        $(3) the hash file the run appends to
#   $(4) environment ($(ASANENV) or empty)
#   $(5) variant folder under $(BUILD) - empty for the plain run
#   $(6) stderr destination: /dev/null, or asan.err for the sanitised runs
#
# A variant needs a working directory of its own: the scripts name their scratch
# (files/, args/, conndb/) by relative path, so shared folders cross-read
# leftovers and race. That makes the session runs parallelisable;
# `$(BUILD)/test`, a symlink, makes it cheap, because `../test/...` is spelled in
# the arguments - and in the pixels - of the argument run.
# The unsaved folder is wiped before every script: hot exit leaves a tab's work
# there when a session quits dirty, and the next script in the same tier would
# otherwise come up with that work restored in its tabs - a start state nobody
# wrote. The restart that proves the read-back lives in hotexit_restart, on a
# folder of its own.
run_session = cd $(BUILD)$(5:%=/)$(5) && \
  rm -rf $(2) files args conndb build/files autotabdb linkdb && mkdir -p files $(CONNDIR) && \
  : > $(6) && rm -f $(3) run.out run_args.out run_seed.out && \
  SQLO_CONFIG_DIR=$(CONNDIR) $(4) \
  xvfb-run -a -s "-screen 0 1280x800x24" \
    $(1) --db files/seed.db --script ../test/scripts/seeddb.script --out run_seedshots \
    > run_seed.out 2>> $(6); rc=$$?; \
  if [ $$rc -ne 0 ]; then \
    echo "FAIL the seed run exited $$rc"; grep -v '^{' run_seed.out | tail -4; rm -f run_seed.out; exit 1; fi; \
  if grep -q '^FAIL' run_seed.out; then grep '^FAIL' run_seed.out; rm -f run_seed.out; exit 1; fi; \
  rm -f run_seed.out; \
  for sc in $(SCRIPTS); do \
    $(call seedconn,$$sc) \
    rm -rf $(CONNDIR)/unsaved && \
    SQLO_CONFIG_DIR=$(CONNDIR) $(4) \
    xvfb-run -a -s "-screen 0 1280x800x24" \
      $(1) --script ../$$sc --out $(2) > run.out 2>> $(6); rc=$$?; \
    grep '^shot' run.out >> $(3); \
    if [ $$rc -ne 0 ]; then \
      echo "FAIL $$sc: the run exited $$rc after $$(grep -c '^shot' run.out) screenshots"; \
      grep -v '^{' run.out | tail -4; rm -f run.out; exit 1; \
    fi; \
    if grep -q '^FAIL' run.out; then grep '^FAIL' run.out; rm -f run.out; exit 1; fi; \
  done; \
  $(call args_run,$(1),$(2),$(3),$(4),$(6)); \
  rm -f run.out

# The hot-exit restart: two processes, one config folder. The first types work
# into a tab, checks the backup landed, and quits; the second, a fresh process
# on the same folder, must come back with the tab, its text, its name and its
# star - and keep the backup on disk. The scripts name the folders ("hotexitcfg"
# for the config dir, "hotexitfiles" for the Save As target), so each tier runs
# them from its own working directory with nothing shared. A tier that skipped
# this could not tell a restore that works from one that never ran.
#   $(1) the binary, as this tier's working directory sees it;
#   $(2) the sanitiser environment, empty for the plain run;
#   $(3) the variant folder under $(BUILD), empty for the plain run - the same
#   folder run_session works in, so the two never share scratch.
hotexit_restart = \
  cd $(BUILD)$(3:%=/)$(3) && \
  rm -rf hotexitcfg hotexitfiles hotexit-s1 hotexit-s2 hotexit-r1.out hotexit-r2.out && \
  mkdir -p hotexitfiles && \
  SQLO_CONFIG_DIR=hotexitcfg $(2) \
  xvfb-run -a -s "-screen 0 1280x800x24" \
    $(1) --script ../test/scripts/hotexit1.script --out hotexit-s1 > hotexit-r1.out 2>&1; rc=$$?; \
  if [ $$rc -ne 0 ]; then echo "FAIL hotexit restart: the first run exited $$rc"; tail -4 hotexit-r1.out; exit 1; fi; \
  if grep -q '^FAIL' hotexit-r1.out; then grep '^FAIL' hotexit-r1.out; exit 1; fi; \
  SQLO_CONFIG_DIR=hotexitcfg $(2) \
  xvfb-run -a -s "-screen 0 1280x800x24" \
    $(1) --script ../test/scripts/hotexit2.script --out hotexit-s2 > hotexit-r2.out 2>&1; rc=$$?; \
  if [ $$rc -ne 0 ]; then echo "FAIL hotexit restart: the second run exited $$rc"; tail -4 hotexit-r2.out; exit 1; fi; \
  if grep -q '^FAIL' hotexit-r2.out; then grep '^FAIL' hotexit-r2.out; exit 1; fi; \
  rm -rf hotexitcfg hotexitfiles hotexit-s1 hotexit-s2 hotexit-r1.out hotexit-r2.out; \
  echo "hotexit restart: the second run came back with the tab, its text and its star"

# The on-open highlight's restart: part 1 leaves a folder with two saved
# connections and two backups in it; part 2 comes back on it and asserts that on
# the first frame the explorer marks the saved connection the tab in front
# remembers - the greyed row, no tree loaded, nothing run, no copy consumed -
# and that the mark follows the tab when it moves. The folder is its own, like
# hotexit's: the walk starts from a desk the app made, not one the battery left.
openhl_restart = \
  cd $(BUILD)$(3:%=/)$(3) && \
  rm -rf openhlcfg openhlfiles openhl-s1 openhl-s2 openhl-r1.out openhl-r2.out && \
  mkdir -p openhlfiles && \
  SQLO_CONFIG_DIR=openhlcfg $(2) \
  xvfb-run -a -s "-screen 0 1280x800x24" \
    $(1) --script ../test/scripts/openhl1.script --out openhl-s1 > openhl-r1.out 2>&1; rc=$$?; \
  if [ $$rc -ne 0 ]; then echo "FAIL openhl restart: the first run exited $$rc"; tail -4 openhl-r1.out; exit 1; fi; \
  if grep -q '^FAIL' openhl-r1.out; then grep '^FAIL' openhl-r1.out; exit 1; fi; \
  SQLO_CONFIG_DIR=openhlcfg $(2) \
  xvfb-run -a -s "-screen 0 1280x800x24" \
    $(1) --script ../test/scripts/openhl2.script --out openhl-s2 > openhl-r2.out 2>&1; rc=$$?; \
  if [ $$rc -ne 0 ]; then echo "FAIL openhl restart: the second run exited $$rc"; tail -4 openhl-r2.out; exit 1; fi; \
  if grep -q '^FAIL' openhl-r2.out; then grep '^FAIL' openhl-r2.out; exit 1; fi; \
  rm -rf openhlcfg openhlfiles openhl-s1 openhl-s2 openhl-r1.out openhl-r2.out; \
  echo "openhl restart: the restored session marked the tab in front's connection"

# The scripts run with the variant folder as cwd, so "build/files/" means
# <variant>/build/files, not <variant>/files. Both go: a run that reads a file a
# previous run wrote is not testing that the app can open a file - the refusal
# tests in particular fail open if the folder survives. Scripts mkdir what they need.

# The battery's worker count. SQLO_SESSION_K overrides it (environment or
# command line); the default scales with the box - half the logical cores,
# capped at 8 - because every worker caps its llvmpipe threads at 2
# (LP_NUM_THREADS=2 in tools/session-par.sh; K>=4 without the cap collapses
# 3x). K=1 is the serial path untouched;
# K>=2 splits the script list across worker processes, each with its own cwd,
# seed database and conncfg (tools/session-par.sh). The argument run and the
# two restart tiers stay serial around the split: five shots and four runs are
# not worth a worker between them, and their ../test paths are spelled in
# their pixels - the serial cwd is what they were recorded on.
SESSION_K := $(if $(SQLO_SESSION_K),$(SQLO_SESSION_K),$(shell k=$$(nproc 2>/dev/null || echo 2); k=$$((k/2)); [ $$k -gt 8 ] && k=8; [ $$k -lt 1 ] && k=1; echo $$k))

shots: dirs $(BUILD)/headless
	@if [ "$(SESSION_K)" -ge 2 ]; then \
	  sh tools/session-par.sh $(BUILD) $(SESSION_K) $(SCRIPTS) || exit 1; \
	  cd $(BUILD) || exit 1; \
	  rm -rf files args conndb build/files autotabdb linkdb && mkdir -p files $(CONNDIR) || exit 1; \
	  SQLO_CONFIG_DIR=$(CONNDIR) xvfb-run -a -s "-screen 0 1280x800x24" ./headless \
	    --db files/seed.db --script ../test/scripts/seeddb.script --out run_seedshots \
	    > run_seed.out 2>/dev/null; rc=$$?; \
	  if [ $$rc -ne 0 ]; then echo "FAIL the seed run exited $$rc"; grep -v '^{' run_seed.out | tail -4; rm -f run_seed.out; exit 1; fi; \
	  if grep -q '^FAIL' run_seed.out; then grep '^FAIL' run_seed.out; rm -f run_seed.out; exit 1; fi; \
	  rm -f run_seed.out; \
	  $(call args_run,./headless,shots,shots.hash,,/dev/null); \
	else \
	  $(call run_session,./headless,shots,shots.hash,,,/dev/null); \
	fi
	@$(call hotexit_restart,./headless,,)
	@$(call openhl_restart,./headless,,)

# $(SHOTS) is the one baseline; every variant is compared against it - the same
# source through four builds has to reach the same pixels. $(1) the hash file,
# $(2) who is reporting, $(3) the sentence on a difference.
compare_shots = if [ -f $(SHOTS) ]; then \
    if cmp -s $(SHOTS) $(1); then \
      echo "$(2) $$(grep -c '^shot' $(SHOTS)) screenshots identical to $(SHOTS)"; \
    else \
      diff -u $(SHOTS) $(1) > $(BUILD)/shots.diff || true; \
      echo "FAIL: $(3)"; head -12 $(BUILD)/shots.diff; exit 1; \
    fi; \
  else echo "no $(SHOTS) baseline yet - run 'make session-update'"; fi

session: shots
	@$(call compare_shots,$(BUILD)/shots.hash,session:,screenshots differ from $(SHOTS); see $(BUILD)/shots.diff)

# look at $(BUILD)/shots/*.png first: the baseline only moves on purpose
session-update: shots
	@cp $(BUILD)/shots.hash $(SHOTS)
	@echo "baseline moved to $(SHOTS)"

# The theme walk on its own: the top strip's zero-black promise in BOTH themes,
# asserted on the surface the script controls. The session battery's shots
# certify the round trip's pixels; this is the strip's own gate - a run that
# fails here has a black band over the light theme or the dark one, the exact
# bug the operator reported. It takes no baseline (the shots it makes are the
# walk's own, compared inside the script with expectcolor/expectpix), so it
# leaves the 321-shot session untouched. The VM battery replays the same script
# against the real window (tools/winsmoke.py); this is the Linux half.
# menuhover.script walks the same theme change a second time, for the title
# bar's menu row: the hover wash must read over the strip's resting tone in
# BOTH schemes, asserted on the row's own pixels - the light theme's menu
# hover reading as no hover was the operator's report, and a rectangle-wide
# "the picture changed" cannot tell a visible step from a 4-level shimmer.
# The two runs share the fresh conndb: opttheme.script's round trip lands on
# Dark, so menuhover.script's "dark first" half starts on the dark scheme.
opttheme: dirs $(BUILD)/headless
	@cd $(BUILD) && rm -rf files conndb opttheme-out opttheme.out menuhover-out menuhover.out && mkdir -p files conndb && \
	SQLO_CARET_SOLID=1 SQLO_CONFIG_DIR=conndb \
	xvfb-run -a -s "-screen 0 1280x800x24" \
	./headless --script ../test/scripts/opttheme.script --out opttheme-out \
	> opttheme.out 2>&1; rc=$$?; \
	if [ $$rc -ne 0 ]; then echo "FAIL opttheme: the run exited $$rc"; grep -v '^{' opttheme.out | tail -4; rm -f opttheme.out; exit 1; fi; \
	if grep -q '^FAIL' opttheme.out; then grep '^FAIL' opttheme.out; rm -f opttheme.out; exit 1; fi; \
	SQLO_CARET_SOLID=1 SQLO_CONFIG_DIR=conndb \
	xvfb-run -a -s "-screen 0 1280x800x24" \
	./headless --script ../test/scripts/menuhover.script --out menuhover-out \
	> menuhover.out 2>&1; rc=$$?; \
	if [ $$rc -ne 0 ]; then echo "FAIL menuhover: the run exited $$rc"; grep -v '^{' menuhover.out | tail -4; rm -f menuhover.out; exit 1; fi; \
	if grep -q '^FAIL' menuhover.out; then grep '^FAIL' menuhover.out; rm -f menuhover.out; exit 1; fi; \
	echo "opttheme: the top strip carries no black in either theme, the round trip lands home, and the menu row's hover reads in both"; \
	rm -rf opttheme-out opttheme.out menuhover-out menuhover.out

# the same session under ASan/UBSan: this is where the widget code touches
# buffers it did not allocate (drag offsets, hit tests, popup indices)
session-asan: dirs $(BUILD)/asan_headless
	@$(call run_session,../asan_headless,shots-asan,shots_asan.hash,$(ASANENV),r-asan,asan.err)
	@$(call hotexit_restart,../asan_headless,$(ASANENV),r-asan)
	@$(call openhl_restart,../asan_headless,$(ASANENV),r-asan)
	@$(call compare_shots,$(BUILD)/r-asan/shots_asan.hash,session: the ASan build renders the same pixels as the plain build -,the ASan session differs from $(SHOTS))
	@if grep -q "ERROR: " $(BUILD)/r-asan/asan.err; then \
	  echo "FAIL: sanitizer report, see $(BUILD)/r-asan/asan.err"; \
	  grep -m2 "ERROR: " $(BUILD)/r-asan/asan.err; exit 1; fi
	@echo "session: ASan/UBSan reported nothing"

# SQL Server over TCP, against real instances - separate from the tiers above, which
# must pass with no SQL Server (a tier that fails when the servers are down is a
# tier someone turns off). Servers are named in SQLO_SQL_SERVERS as host:password.
$(BUILD)/sqlsrv_load: test/sqlserver/sqlsrv_load.c | dirs
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(TDSLIBS)
$(BUILD)/sqlsrv_test: test/sqlserver/sqlsrv_test.c | dirs
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(TDSLIBS)
# The third driver includes libs/data/dat_db.h, so it needs the same objects as
# the app's database layer: sqlite and dblib.
$(BUILD)/sqlsrv_ours: test/sqlserver/sqlsrv_ours.c libs/data/dat_db.h $(OBJ) | dirs
	$(CC) $(CFLAGS) -DDAT_WITH_TDS $< $(OBJ) -o $@ $(LDFLAGS) $(LDLIBS) $(TDSLIBS)

# The binary suite G drives: the program itself with the SQL Server backend in it.
# Built here because a suite that reports "skipped" for a missing binary quietly
# stops running; G is the only suite that moves a connection between addresses -
# the difference between testing the database layer and testing the program.
# One directory per target triple: build/<os>-<arch>/. The TDS configuration
# no longer has a directory of its own: the recursion re-enters make with
# SQLO_TDS=1, which sets SUF=-tds, so the TDS headless driver lands in
# $(BUILD)/headless-tds beside $(BUILD)/headless - neither can masquerade as
# the other, and there is no suffix-stripping dance that could double-suffix
# a name.
tds-headless: | dirs
	@$(MAKE) --no-print-directory SQLO_TDS=1 headless

sqltest: $(BUILD)/sqlsrv_load $(BUILD)/sqlsrv_test $(BUILD)/sqlsrv_ours tds-headless
	# run.sh reads BUILD to find the drivers and defaults its GUI to
	# $(BUILD)/headless-tds; pass the triple directory explicitly so a foreign
	# BUILD= in the environment cannot point the tier at another tree.
	BUILD=$(BUILD) timeout 900 sh test/sqlserver/run.sh

# The native static backend: FreeTDS + OpenSSL compiled for THIS machine
# (nothing cross-compiled - the CI Linux runners are native per arch). One-time,
# ~10 min cold; cached under $HOME/backend-builds like the Windows one.
linuxbackend:
ifeq ($(HOSTOS),linux)
	@sh tools/linuxbackend.sh $(LBTDS)
else
	@echo "FAIL: linuxbackend builds the Linux static backend natively (no cross-compile prefix); this host is $(HOSTTRIPLE)."
	@exit 1
endif

# The same one-time backend build for macOS: tools/osxbackend.sh compiles
# FreeTDS + OpenSSL natively on the runner (arm64 or x86_64, picked from
# uname -m) under the sqlon-mac-<arch> prefix the LBTDS default names, with
# the same sha-pinned tarballs as the Linux script. Only ever run on macOS -
# the script's darwin Configure targets need Apple's toolchain, same as the
# sqlon-mac target needs the Cocoa frameworks.
macbackend:
ifeq ($(HOSTOS),macos)
	@sh tools/osxbackend.sh $(LBTDS)
else
	@echo "FAIL: macbackend needs a macOS host - the script's darwin Configure targets need Apple's toolchain; this host is $(HOSTTRIPLE)."
	@exit 1
endif

# --------------------------------------------------------------- checks ----
#
# The static-TDS gate: the point of linking the backend statically is that the
# shipped binaries carry no FreeTDS/OpenSSL shared library - ldd must show only
# system libraries (EGL/X11/glibc/...). Any libsybdb/libssl/libcrypto in the
# ldd output means the link took a distro package after all. "not found"
# entries fail too: a binary that resolves at build time but not at run time is
# worse than one that refuses to link. Run it as `make SQLO_STATIC_TDS=1
# checkldd` after the static build - the release workflow does exactly that.
# Linux-only by nature (ldd reads ELF); on any other host the target fails
# with a message instead of grading nothing.
ifeq ($(HOSTOS),linux)
checkldd: $(BUILD)/sqlon$(SUF) $(BUILD)/headless$(SUF)
endif
checkldd:
ifeq ($(HOSTOS),linux)
	@fail=0; \
	for b in $(BUILD)/sqlon$(SUF) $(BUILD)/headless$(SUF); do \
	  printf '%-20s' "$$b"; \
	  out=$$(ldd "$$b" 2>&1); \
	  if printf '%s\n' "$$out" | grep -qE 'lib(sybdb|ssl|crypto)\.'; then \
	    echo "FAIL - links a FreeTDS/OpenSSL shared library:"; \
	    printf '%s\n' "$$out" | grep -E 'lib(sybdb|ssl|crypto)\.' | sed 's/^/    /'; fail=1; \
	  elif printf '%s\n' "$$out" | grep -q 'not found'; then \
	    echo "FAIL - unresolved libraries:"; \
	    printf '%s\n' "$$out" | grep 'not found' | sed 's/^/    /'; fail=1; \
	  else \
	    echo "ok - no libsybdb/libssl/libcrypto, everything resolves"; \
	  fi; \
	done; \
	[ $$fail -eq 0 ] || exit 1
else
checkldd:
	@echo "FAIL: checkldd grades the Linux binaries with the native ldd; this host is $(HOSTTRIPLE)."
	@exit 1
endif

# The macOS counterpart of the gate above: the same question - does the
# shipped binary carry a FreeTDS/OpenSSL shared library? - asked with otool -L,
# the Mach-O tool, on the machine that built the binary (the gate is meaningless
# from anywhere else, exactly as ldd is from a foreign libc). otool -L lists
# each binary's load commands; any libsybdb/libssl/libcrypto in them means the
# link took a Homebrew library after all. There is no Mach-O "not found": a
# dylib that exists at build time but not at run time fails at dyld launch,
# not in this list, so the gate is the grep alone. Run it as
# `make SQLO_STATIC_TDS=<prefix> checkldd-mac` on macOS after the static build;
# CI's macOS release job does exactly that. On a non-mac host the target fails
# with a message, same as the sqlon-mac target.
ifeq ($(HOSTOS),macos)
checkldd-mac: $(BUILD)/sqlon$(SUF) $(BUILD)/headless$(SUF)
endif
checkldd-mac:
ifeq ($(HOSTOS),macos)
	@fail=0; \
	for b in $(BUILD)/sqlon$(SUF) $(BUILD)/headless$(SUF); do \
	  printf '%-24s' "$$b"; \
	  out=$$(otool -L "$$b" 2>&1); \
	  if printf '%s\n' "$$out" | grep -qE 'lib(sybdb|ssl|crypto)\.'; then \
	    echo "FAIL - links a FreeTDS/OpenSSL shared library:"; \
	    printf '%s\n' "$$out" | grep -E 'lib(sybdb|ssl|crypto)\.' | sed 's/^/    /'; fail=1; \
	  else \
	    echo "ok - no libsybdb/libssl/libcrypto"; \
	  fi; \
	done; \
	[ $$fail -eq 0 ] || exit 1
else
checkldd-mac:
	@echo "FAIL: checkldd-mac grades the macOS binaries with otool, on the machine that built them; this host is $(HOSTTRIPLE)."
	@exit 1
endif

# ------------------------------------------------------------ how many at once --
# How many checks run at once is a memory decision, not a core one: a screenshot
# run holds ~300 MB resident (690 MB under ASan, plus ~66 MB Xvfb) and a compiler
# job peaks at 663 MB sanitising sqlite3.c. Jobs = min(cores, RAM/1.3 GB, 8); an
# explicit -j overrides. The default is the -j8 row; it is safe because the
# screenshot variants each run in a folder of their own instead of sharing a
# scratch folder.
JOBS ?= $(shell n=$$(nproc 2>/dev/null || echo 2); \
                 m=$$(awk '/MemTotal/{printf "%d", $$2/1024/1300; exit}' /proc/meminfo 2>/dev/null); \
                 [ -n "$$m" ] || m=1; [ "$$m" -lt 1 ] && m=1; j=$$n; \
                 [ "$$m" -lt $$j ] && j=$$m; [ 8 -lt $$j ] && j=8; echo $$j)
ifeq ($(filter -j%,$(MAKEFLAGS)),)
# -j from the machine. Output is kept line by line so two suites cannot write
# half a line into each other's report; --output-sync=line needs make 4.2+, so
# it is added only when this make knows it.
OSYNC := $(shell echo "$(MAKE_VERSION)" | \
                 awk -F. '{print ($$1 > 4 || ($$1 == 4 && $$2 >= 2)) ? "--output-sync=line" : ""}')
MAKEFLAGS += -j$(JOBS) $(OSYNC)
endif

# Cross compiling produces an .exe; it does not produce the .exe that was asked
# for. A dropped resource entry, a manifest that is system-DPI-only, or a link
# against libgcc_dll are all invisible from Linux, so the build reads the PE
# back. The .exe graded is the static TDS one (build/win-x64/sqlon.exe), the
# deliverable; the tree's other Windows exe, build/win-x64/headless.exe (the
# D3D11 VM harness), is not graded here.
#
# test_sql and test_db, compiled in the recipe below, link against these; the
# sqlon.exe prerequisite links the TDS data variant (win_tds_data.o) instead,
# so nothing else would build them and a fresh tree dies at the link with
# "cannot find win_data.o". test_sql links the one data object plus
# win_sqlite3.o: the object exports the whole layer, and the dat_db half names
# the SQLite backend.
checkwin: $(WINBUILD)/sqlon.exe $(WINBUILD)/win_sqlite3.o $(WINLIBDATA)
	python3 tools/checkwin.py $(WINBUILD)/sqlon.exe res/icon16.png res/icon32.png res/logo24.png res/logo48.png res/sqlon.ico
	@echo ""
	@echo "--- the command line, read wide (checkwin.py reads the PE; this runs the code)"
	@echo "    argv[] on Windows arrives in the ANSI code page. Every path in this"
	@echo "    program is UTF-8, so a file name with accents in it names a different"
	@echo "    file - or none - unless the wide command line is decoded. The imports"
	@echo "    say the question was asked; test_argv_win.c under wine answers it."
	@echo "    The byte the accent starts at is counted from the name itself rather"
	@echo "    than spelled as a literal: a literal made the check about the length of"
	@echo "    the build directory, so BUILD=build passed and BUILD=build-win did not."
	$(WINCC) $(CSTD) $(SIZEOPT) $(WARN) $(INC) test/test_argv_win.c -o $(WINBUILD)/test_argv.exe
	@fail=0; \
	for sym in GetOpenFileNameW GetCommandLineW CommandLineToArgvW; do \
	  if $(WINTRIPLE)-objdump -p $(WINBUILD)/sqlon.exe | grep -q " $$sym"; then \
	    echo "ok    the app imports $$sym"; \
	  else echo "FAIL  the app imports $$sym"; fail=1; fi; \
	done; \
	mkdir -p $(WINBUILD)/argswin; \
	head="$(WINBUILD)/argswin/sqlon"; \
	name="$$head$$(printf '\303\251').sql"; \
	printf 'SELECT 1;\n' > "$$name"; \
	ix=$$(printf '%s' "$$head" | wc -c | tr -d ' '); \
	if command -v wine >/dev/null 2>&1; then \
	  got=$$(wine $(WINBUILD)/test_argv.exe "$$name" 2>/dev/null | tr -d '\r'); \
	  for want in "[$$name]" "byte $$ix: c3" "byte $$((ix + 1)): a9" "read [$$name]: opened," "first [SELECT 1"; do \
	    if printf '%s' "$$got" | grep -qF -- "$$want"; then \
	      echo "ok    the Windows command line gives: $$want"; \
	    else echo "FAIL  the Windows command line gives: $$want"; fail=1; fi; \
	  done; \
	  rm -rf $(WINBUILD)/argswin; \
	else \
	  echo "skip  wine is not installed. The imports above say the wide command line"; \
	  echo "      is asked for; nothing here says what it produced, so whether an"; \
	  echo "      accented file name survives is untested on this machine."; \
	fi
	@echo ""
	@echo "--- the host layer, compiled and run as a Windows binary"
	@echo "    Two of its rules can only be answered there: that one file named two"
	@echo "    ways is one file (case, and which way the separator leans), and that a"
	@echo "    UTF-8 name reaches the file. The C library's remove() and stat() are"
	@echo "    the ANSI entries on Windows, so the test deletes and looks up names the"
	@echo "    way the app does - through the converting open - rather than failing on"
	@echo "    a limitation of its own helpers."
	$(WINCC) $(CSTD) $(SIZEOPT) $(WARN) $(INC) test/test_host.c -o $(WINBUILD)/test_host.exe
	@fail=$$fail; \
	if command -v wine >/dev/null 2>&1; then \
	  mkdir -p $(WINBUILD)/winhost; \
	  got=$$( cd $(WINBUILD)/winhost && WINEDEBUG=-all wine ../test_host.exe 2>/dev/null | tr -d '\r' ); \
	  if printf '%s' "$$got" | grep -q ', 0 failures'; then \
	    printf 'ok    %s\n' "$$(printf '%s' "$$got" | tail -1)"; \
	  else \
	    echo "FAIL  the host layer as a Windows binary"; \
	    printf '%s\n' "$$got" | grep '^FAIL' > /dev/null && printf '%s\n' "$$got" | grep '^FAIL' || printf '%s\n' "$$got" | tail -3; \
	    fail=1; \
	  fi; \
	  rm -rf $(WINBUILD)/winhost; \
	else \
	  echo "skip  wine is not installed, so the case rule and the separator rule are"; \
	  echo "      compiled but not run: dat_path_same's Windows half is untested here."; \
	fi
	@echo ""
	@echo "--- the language layer, compiled and run as a Windows binary"
	@echo "    Where a statement ends is decided by this program, not by the engine, and"
	@echo "    the reading is the same C on both systems: the batch separator, the"
	@echo "    terminator inferred at a line break, and the fill-in prompts the explorer"
	@echo "    writes. It is compiled by the Windows compiler against the Windows C"
	@echo "    library and run there, because the binary a person uses is the .exe - a"
	@echo "    word compare or a character class that leans the other way over there would"
	@echo "    cut a script in half on the machine that matters and pass here."
	$(WINCC) $(CSTD) $(SIZEOPT) $(WARN) $(INC) test/test_sql.c -o $(WINBUILD)/test_sql.exe \
	  $(WINBUILD)/win_data.o $(WINBUILD)/win_sqlite3.o
	$(WINCC) $(CSTD) $(SIZEOPT) $(WARN) $(INC) $(WINDEF) test/test_db.c -o $(WINBUILD)/test_db.exe $(WINBUILD)/win_sqlite3.o $(WINLIBDATA)
	@fail=$$fail; \
	if command -v wine >/dev/null 2>&1; then \
	  mkdir -p $(WINBUILD)/winlang; \
	  for t in test_sql test_db; do \
	    got=$$( cd $(WINBUILD)/winlang && WINEDEBUG=-all wine ../$$t.exe 2>/dev/null | tr -d '\r' ); \
	    if printf '%s' "$$got" | grep -q ', 0 failures'; then \
	      printf 'ok    %s as a Windows binary: %s\n' "$$t" "$$(printf '%s' "$$got" | tail -1)"; \
	    else \
	      echo "FAIL  $$t as a Windows binary"; \
	      printf '%s\n' "$$got" | grep '^FAIL' > /dev/null && printf '%s\n' "$$got" | grep '^FAIL' || printf '%s\n' "$$got" | tail -3; \
	      fail=1; \
	    fi; \
	  done; \
	  rm -rf $(WINBUILD)/winlang; \
	else \
	  echo "skip  wine is not installed, so the reading of a script is compiled but not"; \
	  echo "      run as a Windows binary on this machine."; \
	fi; \
	exit $$fail

checkwin-self: $(WINBUILD)/sqlon.exe
	python3 tools/checkwin.py --selftest $(WINBUILD)/sqlon.exe res/icon16.png res/icon32.png res/logo24.png res/logo48.png res/sqlon.ico

# The window-geometry probe and the hit-test matrix, cross-built as Windows
# binaries: the probe runs against the real window on the VM (winncprobe --app,
# after sqlon.exe is up) and against a synthetic window wearing the app's style;
# test_winhit.exe is the same matrix make test runs here, native. Neither is part
# of all/test/checkwin - the VM run is a deliberate act and the report records
# the commands - but the rules live here so the binaries are reproducible.
$(WINBUILD)/winncprobe.exe: tools/winncprobe.c | $(WINBUILD)
	$(WINCC) -std=c11 $(SIZEOPT) -Wall -Wextra -o $@ $< -lgdi32 -luser32

$(WINBUILD)/test_winhit.exe: test/test_winhit.c $(LIB_HDR) $(WINLIBENGINE) $(WINLIBDATA) $(WINLIBUI) $(WINBUILD)/win_sqlite3.o | $(WINBUILD)
	$(WINCC) $(CSTD) $(SIZEOPT) $(WARN) $(INC) test/test_winhit.c $(WINLIBENGINE) $(WINLIBDATA) $(WINLIBUI) $(WINBUILD)/win_sqlite3.o -o $@

winncprobe: $(WINBUILD)/winncprobe.exe
test-winhit-win: $(WINBUILD)/test_winhit.exe

# -------------------------------------------------------------- windows ----
# The cross-built dependencies live on disk, not /tmp: /tmp here is a tmpfs at half
# of RAM, and filling it dies mid-tar with "Disk quota exceeded" - which reads
# like a corrupt download, not a full filesystem.
# WINBACKEND is defined at the top of this section because $(WINBKFLAGS) and
# $(WINCOPT) below expand it immediately: defined further down they read an empty
# path, the stamp comes back empty, and the link quietly stops being an LTO link.
# The -arm64 suffix follows WINT: the x64 and ARM64 dependency trees are separate
# (the archives are not interchangeable), and tools/winbackend.sh takes the same
# triple from SQLON_WIN_TRIPLE below. The x64 line stays byte-identical to what
# it was before the arm64 leg: release.yml's winbackend cache key hashes this
# line, and moving it would throw the x64 backend cache away once.
WINBACKEND ?= $(HOME)/backend-builds/sqlon-winbackend
ifeq ($(WINT),arm64)
WINBACKEND := $(HOME)/backend-builds/sqlon-winbackend-arm64
endif
# The cross compiler is mingw-w64's gcc for x86_64 and the llvm-mingw clang
# wrapper for aarch64 (WINCC/WINDRES/WINSTRIP above, named per triple), so its
# LTO flag is the GCC way either way, set separately from $(LTO). The link must
# use -flto when the archives were built with it; the stamp tools/winbackend.sh
# writes is the answer, not a guess - an LTO-bitcode archive linked without the
# flag fails with a linker-plugin message that reads like a broken toolchain.
# = and not :=: read before WINBACKEND is assigned; immediate expansion would cat
# a nonexistent path, yield empty, and silently lose the LTO link.
WINBKFLAGS = $(shell cat $(WINBACKEND)/bkcflags 2>/dev/null)
# ------------------------------------------------- windows, GPU backend -----
# Direct3D 11 is the default rendering path on Windows: d3d11.dll and dxgi.dll
# ship with every Windows since Vista (Server Core included), and WARP - the
# software rasterizer - is built into d3d11.dll, so a machine without a GPU
# driver still renders. The GL path stays compilable as the opt-in escape
# hatch: `make SQLO_GPU_GL=1 windows-tds`.
# SQLO_GPU_D3D11 selects the backend inside ng_gpu.h (exactly one backend per
# binary); the shaders are HLSL compiled at startup by d3dcompiler_47.dll
# (LoadLibrary'd, so a machine without it gets a message, not a missing import
# - and this cross machine has no fxc/dxc, so build-time DXBC is not an option
# here; the HLSL sources live in libs/engine/ng_shaders_dx11.h).
ifeq ($(filter 1,$(SQLO_GPU_GL)),)
WINGPUDEF   := -DSQLO_GPU_D3D11
WINGPU_LIBS := -ld3d11 -ldxgi
else
WINGPUDEF   :=
WINGPU_LIBS := -lopengl32
endif

# One value, from either cause: SQLO_LTO=1 asked for it, or the backend carries it.
# Nested rather than two $(if)s so the stamp name holds one flag string either way.
# Two -flto occurrences in `make -n` output is normal (sqlite object + link).
WINLTO  ?= $(if $(filter 1,$(SQLO_LTO)),-flto,$(if $(filter -flto,$(WINBKFLAGS)),-flto,))
WINSTAMP := $(WINBUILD)/.wincc-$(shell printf '%s|%s|%s' "$(shell $(WINCC) --version 2>/dev/null | head -1)" "$(WINLTO)" "$(WINGPUDEF)" | tr -c 'A-Za-z0-9.-' '_')
# The win-x64 directory gets a rule of its own: the generic `dirs` makes the
# HOST triple's directory, and the cross build needs its target directory to
# exist whatever the host is.
$(WINBUILD):
	@mkdir -p $@

$(WINSTAMP): | $(WINBUILD)
	@rm -f $(WINBUILD)/.wincc-*
	@touch $@
WINDEF  := -DWIN32_LEAN_AND_MEAN -DDAT_WITH_SQLITE
# The two Windows links take the same compilation flags, named once: spelled out
# in each rule, duplication lost -Wl,--gc-sections from the backend rule while
# the plain rule had it.
WINCOPT := $(CSTD) $(SIZEOPT) $(WINLTO) $(WARN) $(RGFWWARN) $(INC) $(WINDEF) $(WINGPUDEF)
# The cross-compiled object lists (WINLIBENGINE, WINLIBDATA, WINLIBTDSDATA,
# WINLIBUI) are defined up beside DATA_OBJ: make expands prerequisites when it
# reads a rule, and checkwin - above this section - names WINLIBDATA.
WINLIBS := $(WINGPU_LIBS) -lgdi32 -luser32 -lcomdlg32 -lshell32 -lole32 -luuid \
           -ldwmapi -mwindows -static-libgcc -static
# A console window flashing at startup can only happen if the .exe ends up
# linked as console-subsystem, so the link checks the PE header instead of
# trusting the flags: Subsystem must read 00000002 (Windows GUI) or the build
# fails here rather than in the field. Skipped silently when no objdump exists.
define win_gui_check
	@obj=$$(command -v $(WINTRIPLE)-objdump || command -v objdump); \
	if [ -n "$$obj" ]; then \
	  sub=$$($$obj -p $@ 2>/dev/null | awk '/^[[:space:]]*Subsystem[[:space:]]/{print $$2}'); \
	  if [ "$$sub" != "00000002" ]; then \
	    echo "FAIL $@: PE Subsystem is '$$sub', not 00000002 (Windows GUI) -"; \
	    echo "     a console-subsystem link flashes a console window at startup."; \
	    exit 1; \
	  fi; \
	fi
endef

# ------------------------------------------------- windows, with a backend ----
# The SQL Server backend on Windows is FreeTDS' DB-Library, same code as the Linux
# `make SQLO_TDS=1` build, linked from static Windows libraries so the download stays
# one .exe: the only DLLs it imports are the ones every Windows install has.
# `make winbackend` cross-compiles those libraries (one-time, downloads FreeTDS and
# OpenSSL, ~10 min); `make windows-tds` then links the program against them.
WINFTDS    := $(WINBACKEND)/ftds
WINOSSL    := $(WINBACKEND)/openssl
# One archive for the driver: FreeTDS' libsybdb.a is a convenience archive already
# containing the TDS protocol core, so the link is three .a files, not a chain of
# six - the part of "statically built" that usually goes wrong when libraries are
# hand-listed.
WINDBLIB   := $(WINFTDS)/lib/libsybdb.a $(WINOSSL)/lib64/libssl.a $(WINOSSL)/lib64/libcrypto.a

# The triple goes into the environment so the script compiles for the same
# target the Makefile links against (WINTRIPLE), not just its own default.
winbackend:
	@env SQLON_WIN_TRIPLE=$(WINTRIPLE) sh tools/winbackend.sh $(WINBACKEND)

# The ARM64 backend: the same script and the same target with WINT pinned, so
# WINBACKEND and the compiler triple follow it. `make winbackend WINT=arm64`
# is the same thing; the name exists so the workflows read like the x64 leg.
winbackend-arm64:
	@$(MAKE) --no-print-directory WINT=arm64 winbackend

# windres picks its output format from the file name, and ld cannot read a .res:
# the resource script has to become a COFF object (-O coff) to be linkable.
$(WINBUILD)/appres.o: res/resources.rc res/sqlon.ico res/sqlon.manifest $(WINSTAMP) | $(WINBUILD)
	$(WINDRES) -O coff res/resources.rc -o $@

# -static is what keeps this one file: mingw carries winpthread as both
# libwinpthread.a and libwinpthread.dll.a, and without -static the link takes the
# DLL import. Measured both ways on the same source: with -static the import table
# is OS-only; without it `DLL Name: libwinpthread-1.dll` appears. (-Wl,-Bstatic
# around -lwinpthread does the same job; -static is the flag the plain rule already
# carries, so it is the one used rather than two ways of saying it.)
$(WINBUILD)/sqlon.exe: $(APP_SRC) $(APP_HDR) $(LIB_HDR) $(WINBUILD)/win_sqlite3.o $(WINBUILD)/appres.o $(WINDBLIB) $(WINLIBENGINE) $(WINLIBTDSDATA) $(WINLIBUI) | $(WINBUILD)
	$(WINCC) $(WINCOPT) -I$(WINFTDS)/include -DDAT_WITH_TDS \
	  $(APP_SRC) $(WINBUILD)/win_sqlite3.o $(WINBUILD)/appres.o \
	  $(WINLIBENGINE) $(WINLIBTDSDATA) $(WINLIBUI) \
	  $(WINDBLIB) $(WINGPU_LIBS) -lgdi32 -luser32 -lcomdlg32 -lshell32 -lole32 -luuid \
	  -ldwmapi -lws2_32 -lcrypt32 -ladvapi32 -lm -mwindows -static-libgcc -static $(WINLDF) -o $@
	$(win_gui_check)

windows-tds: $(WINBUILD)/sqlon.exe

$(WINBUILD)/win_sqlite3.o: third_party/sqlite/sqlite3.c $(WINSTAMP) | $(WINBUILD)
	$(WINCC) $(SQLITE_OPT) $(WINLTO) -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_DEPRECATED \
	  -DSQLITE_THREADSAFE=1 -DSQLITE_DEFAULT_MEMSTATUS=0 -c $< -o $@

$(WINBUILD)/win_engine.o: libs/engine/engine.c $(ENGINE_HDR) $(WINSTAMP) | $(WINBUILD)
	$(WINCC) $(WINCOPT) -c libs/engine/engine.c -o $@

$(WINBUILD)/win_data.o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(WINSTAMP) | $(WINBUILD)
	$(WINCC) $(WINCOPT) -c $< -o $@

$(WINBUILD)/win_ui.o: libs/ui/ui.c $(UI_HDR) $(ENGINE_HDR) $(WINSTAMP) | $(WINBUILD)
	$(WINCC) $(WINCOPT) -c libs/ui/ui.c -o $@

# ------------------------------------------------ windows screenshot binary ----
# The session harness as a Windows binary: the same test/scripts battery and the
# same shots.sha format, rendered through the D3D11 backend the desktop .exe
# uses (SQLO_GPU_D3D11 comes from $(WINCOPT)). It needs no window and no GL:
# main_headless.c skips the EGL path entirely under SQLO_GPU_D3D11 and renders
# into an offscreen FBO. This is the binary tools/winsmoke.py uploads to the
# Windows VM (the real-D3D11 pixel gate, .pi/skills/winvmsmoke); build it with
# `make $(WINBUILD)/headless.exe` - the pixels belong to the VM's rasterizer,
# and the baseline is recorded there (tools/winsmoke.py --mode record).
$(WINBUILD)/headless.exe: src/main_headless.c $(APP_HDR) $(LIB_HDR) \
    $(WINBUILD)/win_sqlite3.o $(WINLIBENGINE) $(WINLIBDATA) $(WINLIBUI) | $(WINBUILD)
	$(WINCC) $(WINCOPT) src/main_headless.c $(WINBUILD)/win_sqlite3.o \
	  $(WINLIBENGINE) $(WINLIBDATA) $(WINLIBUI) -o $@ $(WINLDF) $(WINLIBS)

$(WINBUILD)/win_tds_data.o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(WINSTAMP) | $(WINBUILD)
	$(WINCC) $(WINCOPT) -I$(WINFTDS)/include -DDAT_WITH_TDS -c $< -o $@

# --------------------------------------------------------------- macos ------
# The native macOS build, phase 1 of the port: the same main_desktop.c and
# main_headless.c the Linux and Windows binaries link, on RGFW's
# Cocoa/NSOpenGL path - the __APPLE__ branches in the sources select it. No
# EGL, no X11: RGFW loads OpenGL at run time from the com.apple.opengl
# bundle, so the link names no GL library at all. Phase 2 added the static
# FreeTDS+OpenSSL backend (tools/osxbackend.sh): `make sqlon-mac
# SQLO_STATIC_TDS=<prefix>` links the same archives the Linux static build
# does, into the same triple directory as sqlon-tds. No .app bundle, no
# signing, no release artifacts yet; those and the pixel baselines come
# later. The build lives in the host's triple directory (build/macos-<arch>/)
# and shares it with the generic objects - which is why the macOS objects
# carry a mac_ prefix: a generic sqlite3.o and this sqlite3.o are compiled
# with different flag sets and are not interchangeable.
#
# The structure mirrors the Windows section: a stamp naming the compiler (so
# a toolchain change invalidates the objects), per-TU objects, one link.
# LTO follows the same SQLO_LTO switch as everywhere else - off by default.
# Header dependencies come from the prerequisite header lists (the same shape
# the Linux rules use), not -MMD depfiles: a header change re-runs the rule.
MACCC   ?= clang
# $(DEFS) is -DDAT_WITH_SQLITE by default and gains -DDAT_WITH_TDS under
# SQLO_TDS=1 - the same define set the Linux CFLAGS carry, so the static
# backend link (phase 2) compiles the TDS data layer in exactly like Linux's
# does, and the non-TDS expansion is byte-identical to the old hardcoded
# -DDAT_WITH_SQLITE.
MACCOPT := $(CSTD) $(SIZEOPT) $(WARN) $(RGFWWARN) $(INC) $(DEFS) $(LTO)
# The link set for RGFW's macOS backend: it drives AppKit/CoreGraphics
# through the ObjC runtime (NSWindow, NSOpenGLContext, NSPasteboard), so
# Cocoa, CoreVideo and IOKit are named explicitly and -lobjc is the ObjC
# runtime itself. No -lEGL, no -lX11, and no -lOpenGL either - GL is loaded
# at run time from com.apple.opengl, which is the point of the _OpenGL API
# surface. -lm/-lpthread are libSystem stubs on macOS and cost nothing.
MACLIBS := -framework Cocoa -framework CoreVideo -framework IOKit -lobjc -lm -lpthread
# The static-TDS backend (SQLO_STATIC_TDS=<prefix>, or any SQLO_TDS=1 build):
# the same link set the Linux static build uses, appended AFTER the frameworks.
# Under SQLO_STATIC_TDS, TDSLIBS is the three archives in dependency order
# (libsybdb first, then the TLS/crypto libraries it calls into, then the system
# libraries that resolve what is left) - a static archive's undefined symbols
# resolve against the libraries that FOLLOW it on the line only. Under a plain
# SQLO_TDS=1, TDSLIBS is the system -lsybdb. The backend headers ride in $(INC)
# and -DDAT_WITH_TDS in $(DEFS) (both set in the TDS block above); the backend's
# LTO stamp is read back into $(LTO) there too, so MACCOPT, SQLITE_CFLAGS and
# the MACSTAMP all see the same flag.
ifeq ($(SQLO_TDS),1)
MACLIBS += $(TDSLIBS)
endif
# The macOS section builds only on a macOS host: clang with the Cocoa SDK.
# Elsewhere the phony targets below fail with a message, and the TRIPLE guard
# at the top of the file rejects macos-* triples before any rule reads them.
ifeq ($(HOSTOS),macos)
MACSTAMP := $(BUILD)/.maccc$(SUF)-$(shell printf '%s|%s|%s' "$(shell $(MACCC) --version 2>/dev/null | head -1)" "$(LTO)" "$(DEFS)" | tr -c 'A-Za-z0-9.-' '_')
MACDATA_OBJ := $(BUILD)/mac_data$(SUF).o

$(MACSTAMP): | dirs
	@rm -f $(BUILD)/.maccc*
	@touch $@

$(BUILD)/mac_sqlite3.o: third_party/sqlite/sqlite3.c third_party/sqlite/sqlite3.h $(MACSTAMP) | dirs
	$(MACCC) $(SQLITE_CFLAGS) -c $< -o $@

$(BUILD)/mac_engine.o: libs/engine/engine.c $(ENGINE_HDR) $(MACSTAMP) | dirs
	$(MACCC) $(MACCOPT) -c libs/engine/engine.c -o $@

$(BUILD)/mac_data$(SUF).o: libs/data/data.c $(DATA_HDR) $(ENGINE_HDR) $(MACSTAMP) | dirs
	$(MACCC) $(MACCOPT) -c $< -o $@

$(BUILD)/mac_ui.o: libs/ui/ui.c $(UI_HDR) $(ENGINE_HDR) $(MACSTAMP) | dirs
	$(MACCC) $(MACCOPT) -c libs/ui/ui.c -o $@

# The desktop GUI binary: the app TU compiled at link time, the same shape as
# the Linux $(BUILD)/sqlon rule and the Windows $(WINBUILD)/sqlon.exe rule.
# On a macOS host the triple directory IS $(BUILD), so the app binary owns the
# canonical name - the X11/EGL pair that would collide with it is Linux-only.
$(BUILD)/sqlon$(SUF): $(APP_SRC) $(APP_HDR) $(LIB_HDR) libs/engine/ng_res_data.h \
                   $(BUILD)/mac_sqlite3.o $(BUILD)/mac_engine.o $(MACDATA_OBJ) \
                   $(BUILD)/mac_ui.o $(MACSTAMP) | dirs
	$(MACCC) $(MACCOPT) $(APP_SRC) $(BUILD)/mac_sqlite3.o $(BUILD)/mac_engine.o \
	  $(MACDATA_OBJ) $(BUILD)/mac_ui.o $(MACLIBS) -o $@

# The scripted UI driver on the same Cocoa path: a hidden RGFW window hosts
# the GL context and the session renders into an FBO (main_headless.c). The
# pixel baselines are a later phase - this target exists so CI compile-checks
# the macOS headless path.
$(BUILD)/headless$(SUF): src/main_headless.c $(APP_HDR) $(LIB_HDR) libs/engine/ng_res_data.h \
                      $(BUILD)/mac_sqlite3.o $(BUILD)/mac_engine.o $(MACDATA_OBJ) \
                      $(BUILD)/mac_ui.o $(MACSTAMP) | dirs
	$(MACCC) $(MACCOPT) src/main_headless.c $(BUILD)/mac_sqlite3.o \
	  $(BUILD)/mac_engine.o $(MACDATA_OBJ) $(BUILD)/mac_ui.o $(MACLIBS) -o $@
endif

# The macOS phony targets: on a macOS host they are the canonical sqlon/
# headless of the triple directory; anywhere else they fail with the reason,
# not a missing-rule shrug.
ifeq ($(HOSTOS),macos)
sqlon-mac: $(BUILD)/sqlon$(SUF)
headless-mac: $(BUILD)/headless$(SUF)
else
sqlon-mac:
	@echo "FAIL: sqlon-mac needs a macOS host (clang with the Cocoa SDK); this host is $(HOSTTRIPLE) - the macos-* triples are built on macOS runners only."
	@exit 1

headless-mac:
	@echo "FAIL: headless-mac needs a macOS host (clang with the Cocoa SDK); this host is $(HOSTTRIPLE) - the macos-* triples are built on macOS runners only."
	@exit 1
endif

# One directory to remove, because one directory now holds everything:
# build/ - every triple, every configuration - plus gen/. The old scheme kept
# a directory per configuration (build/, build-tds/, build-win/, build-mac/)
# and clean had to name them all; build-win once sat with a .exe three
# features behind, unreachable from clean. There is nothing left to name.
clean:
	rm -rf build $(GEN)

-include $(BUILD)/*.d
#!/bin/sh
#
# tools/winshots.sh - the screenshot battery through the Windows headless binary.
#
# The Linux baseline (test/shots.sha) is GL-produced; the D3D11 rasterizer on
# Windows differs in the last bits, so Windows needs its own baseline, recorded
# on Windows. This runner replays the same test/scripts battery through
# build/win-x64/headless.exe (make build/win-x64/headless.exe) - the D3D11 backend, no window,
# offscreen FBO - and produces/compares test/shots-win-d3d11.sha in the same
# format as shots.sha.
#
# Usage (from the repository root):
#   sh tools/winshots.sh run       replay the battery -> $OUTDIR/shots.hash
#   sh tools/winshots.sh record    replay, then move the result to $SHOTS
#   sh tools/winshots.sh verify    replay, then compare against $SHOTS
#
# On a Windows box (Git Bash or any POSIX shell), native:
#   make build/win-x64/headless.exe (or use a prebuilt build/win-x64/headless.exe)
#   sh tools/winshots.sh record
#   git add test/shots-win-d3d11.sha && git commit
#   sh tools/winshots.sh verify  # every later change is now graded
#
# Under wine on Linux/CI (plumbing validation only - wine's d3d11 is not
# pixel-trustworthy, so its output must NOT become the baseline; the real gate
# is tools/winsmoke.py on the Windows VM):
#   WINE="xvfb-run -a wine" sh tools/winshots.sh run
# (wine's wined3d creates its Vulkan adapter behind a window, so a display -
#  real or xvfb - has to exist.)
#
# Environment:
#   WINEXE   the Windows headless binary, relative to the repo root
#            (default build/win-x64/headless.exe)
#   WINE     command prefix that runs a Windows exe (default: empty = native)
#   TRIPLE   the host triple the run folder is named for (default: detected
#            from uname, the same scheme the Makefile uses)
#   OUTDIR   working folder for the run (default build/<triple>/shots-win);
#            deleted inside before the run, like the Linux session variant folders
#   SHOTS    the baseline file (default test/shots-win-d3d11.sha)
# Unlike the Makefile's run_session there is no `set -e` here either: every run's
# exit status is captured and reported by name, which is what the checks below do.
REPO=$(cd "$(dirname "$0")/.." && pwd) || exit 1
cd "$REPO"
# The host triple, same detection as the Makefile: the run folder lands under
# build/<os>-<arch>/ beside the binaries this battery replays.
os=$(uname -s | tr 'A-Z' 'a-z')
case $os in
  darwin) os=macos;;
  mingw* | msys* | cygwin*) os=win;;
esac
arch=$(uname -m)
case $arch in
  x86_64 | amd64) arch=x64;;
  aarch64 | arm64) arch=arm64;;
esac
TRIPLE=${TRIPLE:-$os-$arch}
WINEXE=${WINEXE:-build/win-x64/headless.exe}
WINE=${WINE:-}
OUTDIR=${OUTDIR:-build/$TRIPLE/shots-win}
SHOTS=${SHOTS:-test/shots-win-d3d11.sha}
MODE=${1:-run}
# SHOTS is spelled relative to the repo root; the battery runs inside $OUTDIR,
# so make it absolute once, here, rather than assuming how deep $OUTDIR is.
case "$SHOTS" in /*) SHOTSABS="$SHOTS";; *) SHOTSABS="$REPO/$SHOTS";; esac

# The Makefile's SCRIPTS battery, same order, minus the nine Linux-only scripts:
# combo/comboanim/edsel (their shots are Linux-GL-specific, absent from
# shots-win-d3d11.sha), hotexit (it runs through its own restart tier in
# `make session`, not as a standalone replay), intelli/treereveal
# (assertion-only walks - the completion popup's pixels are session.script's,
# which is here, and the reveal's settled pixels are the ones the existing
# shots certify), and modalcursor/transoff/cmbodiag (the transitions-tier
# walks - the off-state comparison reads this run's own shotq frames, and the
# combobox reveal walks per-frame q against the desktop gate's verdict, the
# tier comboanim belongs to). staledb.script is assertion-only too, and does
# run. Keep the rest in sync with tools/winsmoke.py's list when SCRIPTS changes.
SCRIPTS="test/scripts/session.script test/scripts/file.script test/scripts/pick.script \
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
test/scripts/xcross.script test/scripts/staledb.script \
test/scripts/explorerux.script \
test/scripts/autotab.script \
test/scripts/dpi.script \
test/scripts/repl.script \
test/scripts/closeall.script"

[ -f "$WINEXE" ] || { echo "FAIL $WINEXE not found - run 'make build/win-x64/headless.exe' first"; exit 1; }

# The battery runs with its working directory inside $OUTDIR (the scripts name
# their scratch by relative path), and spells ../test/... - so the folder above
# $OUTDIR must carry the test symlink. The Makefile's dirs target makes it;
# make it here too, for a run that never invoked make.
[ -e "$(dirname "$OUTDIR")/test" ] || ln -sfn ../../test "$(dirname "$OUTDIR")/test" 2>/dev/null

# The exe path is made absolute once, here: the battery runs inside $OUTDIR,
# and a depth walk out of it can only get the relative path wrong.
case "$WINEXE" in
  /*) EXE="$WINEXE";;
  *)  EXE="$REPO/$WINEXE";;
esac

rm -rf "$OUTDIR" && mkdir -p "$OUTDIR"
cd "$OUTDIR"

rm -rf shots files args conndb build/files && mkdir -p files conncfg && \
  : > run.err && rm -f shots.hash run.out run_args.out run_seed.out && \
  SQLO_CONFIG_DIR=conncfg $WINE "$EXE" --db files/seed.db --script ../test/scripts/seeddb.script --out run_seedshots > run_seed.out 2>> run.err; rc=$?; \
  if [ $rc -ne 0 ]; then echo "FAIL the seed run exited $rc"; grep -v '^{' run_seed.out | tail -4; rm -f run_seed.out; exit 1; fi; \
  if grep -q '^FAIL' run_seed.out; then grep '^FAIL' run_seed.out; rm -f run_seed.out; exit 1; fi; \
  rm -f run_seed.out; \
  for sc in $SCRIPTS; do \
    rm -rf conncfg && mkdir -p conncfg && \
    case "$sc" in *conn.script|*savestart.script|*treesel.script|*tabseldisc.script) cp ../test/conn/connections.ini conncfg/connections.ini;; esac; \
    SQLO_CONFIG_DIR=conncfg $WINE "$EXE" --script "../$sc" --out shots > run.out 2>> run.err; rc=$?; \
    grep '^shot' run.out | tr -d '\r' >> shots.hash || true; \
    if [ $rc -ne 0 ]; then \
      echo "FAIL $sc: the run exited $rc after $(grep -c '^shot' run.out) screenshots"; \
      grep -v '^{' run.out | tail -4; rm -f run.out; exit 1; \
    fi; \
    if grep -q '^FAIL' run.out; then grep '^FAIL' run.out; rm -f run.out; exit 1; fi; \
  done

# The startup run: files as arguments rather than script commands - an argument
# is read before the window exists, and on Windows arrives in the ANSI code page
# unless converted (sqlo_host_argv); nothing in a script can exercise that. The
# e-acute is octal bytes so the name's bytes cannot be changed by this file's or
# the terminal's encoding. (Same as args_run in the Makefile.)
ca="caf$(printf '\303\251').sql"; \
mkdir -p args; \
printf 'SELECT * FROM Person;\n' > "args/$ca"; \
rm -rf conncfg; mkdir -p conncfg; \
SQLO_CONFIG_DIR=conncfg $WINE "$EXE" --script ../test/scripts/args.script \
  --out shots --db files/seed.db ../test/args/seed.sql "args/$ca" ../test/args/seed.sql args/nope.sql args \
  > run_args.out 2>> run.err; rc=$?; \
grep '^shot' run_args.out | tr -d '\r' >> shots.hash || true; \
if [ $rc -ne 0 ]; then \
  echo "FAIL the argument run exited $rc after $(grep -c '^shot' run_args.out) screenshots"; \
  grep -v '^{' run_args.out | tail -4; rm -f run_args.out; exit 1; fi; \
if ! grep -q '^shot' run_args.out; then \
  echo "FAIL the argument run drew no screenshots - it did not start, or it died"; \
  echo "     before the first one; the baseline would then be short and"; \
  echo "     only the count would say so"; grep '^FAIL' run_args.out || true; \
  rm -f run_args.out; exit 1; fi; \
if grep -q '^FAIL' run_args.out; then grep '^FAIL' run_args.out; rm -f run_args.out; exit 1; fi; \
rm -f run_args.out

n=$(grep -c '^shot' shots.hash)
echo "winshots: $n screenshots replayed through $WINEXE"

case "$MODE" in
  run)
    echo "hash file: $OUTDIR/shots.hash (baseline untouched)";;
  record)
    cp shots.hash "$SHOTSABS"
    echo "baseline recorded: $SHOTS ($n shots) - commit it; it belongs to this machine's rasterizer";;
  verify)
    if [ ! -f "$SHOTSABS" ]; then
      echo "no $SHOTS baseline yet - on the Windows box run 'sh tools/winshots.sh record'"; exit 1; fi
    if cmp -s "$SHOTSABS" shots.hash; then
      echo "verify: $n screenshots identical to $SHOTS";
    else
      diff -u "$SHOTSABS" shots.hash > shots.diff || true;
      echo "FAIL: screenshots differ from $SHOTS; see $OUTDIR/shots.diff"; head -12 shots.diff; exit 1;
    fi;;
  *) echo "usage: sh tools/winshots.sh run|record|verify"; exit 1;;
esac
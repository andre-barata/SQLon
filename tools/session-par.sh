#!/bin/sh
# tools/session-par.sh - the `make shots` battery split across K worker processes.
#
# Usage (from the repository root, as `make shots` calls it):
#   sh tools/session-par.sh <build-dir> <K> <script>...
#
# The battery is 43 scripts that render a window and hash its pixels; serially
# the script phase is ~31 s of a ~33 s run.
# The scripts name their scratch by relative path - files/, conndb/,
# build/files/, conncfg - so the only isolation that cannot leak is a working
# directory of its own, the shape the Makefile already gives the ASan variant
# folder. Each worker gets <build-dir>/w<K>: its own cwd, its own seed
# database (its own seed run, before its scripts), its own conncfg (emptied and
# re-seeded before every script, exactly as the serial path does), its own
# hash file and PNG folder. The product stays single-threaded - this is test
# tooling; nothing in src/ or libs/ is aware of it. K=1 never comes through
# here: the Makefile keeps the serial path for it, untouched.
#
# Every worker caps its llvmpipe threads at LP_NUM_THREADS=2. The default is
# one thread per logical core per process, and K>=4 workers then oversubscribe
# the box into a measured 3x collapse (single-script replication: K=4 default
# 18.2 s, K=4 with the cap 6.5 s).
#
# The partition is dependency-aware. Contiguous runs of the script list,
# balanced by shot count, so each worker's scripts keep battery order and the
# chunks stay balanced (session.script alone is 84 of the 307 shots). The
# audit behind it - what filesystem state crosses script boundaries:
#
#   conndb/        every script that touches it creates it first (`mkdir` is
#                  mkdir_p, idempotent), with one exception: offconn.script
#                  reads the saved record's conndb/one.db and connects it, and
#                  a connect into a folder that is not there fails - a stride
#                  split broke exactly this at K=8. The worker that runs
#                  offconn.script gets `mkdir -p conndb` in its preamble, which
#                  is the whole of the dependency: nothing creates one.db before
#                  offconn in serial either (tabseldisc.script, which connects
#                  it, comes later), and no script asserts a folder's absence.
#   files/seed.db  the seed run makes it in every worker's cwd before any
#                  script; scripts only read it - session.script's one CREATE
#                  TABLE (ZzDemo) is dropped again inside the same script,
#                  before it ends, which is what keeps the serial successors
#                  honest and the workers' copies alike.
#   conncfg        emptied and re-seeded before every script here as in serial,
#                  so nothing crosses between scripts there.
#   build/files, autotabdb, linkdb, files/proof.db
#                  every name under them is script-private.
#
# The argument run and the two restart tiers are not split: `make shots` keeps
# them serial around this driver, in the build dir, on the serial cwd - five
# shots and four runs are not worth a worker between them, and their ../test
# paths are spelled in their pixels.
#
# Output: <build-dir>/shots.hash - the workers' hash files concatenated in
# battery order, which is the order test/shots.sha records - and
# <build-dir>/shots/*.png. Exits non-zero, naming the worker and the script,
# on any run that exits badly or prints FAIL; the per-worker stderr is kept in
# <build-dir>/w<K>/err.
set -u

BUILD=$1; K=$2; shift 2

# --- the script list: count, and the shot-count partition ------------------
# Boundaries at TOTAL*i/K shots; a chunk closes only when the shots so far
# have reached its share AND a script follows it, so the last chunk always
# takes the list's tail - the zero-shot scripts at its end (hotexit,
# modalcursor, transoff assert without printing a shot line).
N=0; TOTAL=0
for sc in "$@"; do
    N=$((N+1))
    TOTAL=$((TOTAL+$(grep -c '^shot ' "$sc")))
done
[ "$K" -gt "$N" ] && K=$N
if [ "$K" -lt 1 ]; then echo "FAIL session-par: K must be at least 1"; exit 1; fi

CHUNKS=""
acc=0; cur=1; idx=0; list=""
for sc in "$@"; do
    idx=$((idx+1))
    acc=$((acc+$(grep -c '^shot ' "$sc")))
    list="$list $sc"
    if [ "$cur" -lt "$K" ] && [ "$idx" -lt "$N" ] && \
       [ $((acc*K)) -ge $((cur*TOTAL)) ]; then
        if [ -z "$CHUNKS" ]; then CHUNKS="$list"; else CHUNKS="$CHUNKS|$list"; fi
        list=""; cur=$((cur+1))
    fi
done
if [ -z "$CHUNKS" ]; then CHUNKS="$list"; else CHUNKS="$CHUNKS|$list"; fi

# --- a clean slate for the outputs the driver assembles ---------------------
rm -rf "$BUILD/shots" "$BUILD/shots.hash"

# --- one worker: its own folder, its own seed run, its scripts in order -----
# Mirrors the Makefile's run_session step for step - the same seed check, the
# same per-script seedconn, the same exit-status and FAIL checks, the same
# `grep '^shot'` into the hash - with the worker's own folder as the cwd.
run_worker() {
    wk=$1; wsub=$2
    mkdir -p "$BUILD/w$wk"
    cd "$BUILD/w$wk" || exit 1
    # the scratch a serial run wipes before the battery (minus `shots`, which
    # the worker makes with its first run, and minus args, the argument tier's)
    rm -rf files conndb build autotabdb linkdb run_seedshots shots err \
           run.out run_seed.out shots.hash
    mkdir -p files conncfg
    # the dependency provisioning, per the audit above: offconn.script is the
    # one script that reads conndb/ without creating it
    case " $wsub " in *offconn.script*) mkdir -p conndb ;; esac
    # the seed run, as run_session does it: the sample tables before any script
    SQLO_CONFIG_DIR=conncfg LP_NUM_THREADS=2 \
    xvfb-run -a -s "-screen 0 1280x800x24" \
      ../headless --db files/seed.db --script ../test/scripts/seeddb.script \
      --out run_seedshots > run_seed.out 2>> err
    wrc=$?
    if [ $wrc -ne 0 ]; then
        echo "FAIL worker $wk: the seed run exited $wrc"
        grep -v '^{' run_seed.out | tail -4
        exit 1
    fi
    if grep -q '^FAIL' run_seed.out; then grep '^FAIL' run_seed.out; exit 1; fi
    rm -f run_seed.out
    : > shots.hash
    for wsc in $wsub; do
        # seedconn, as the Makefile spells it: every run gets its own folder,
        # emptied first; the four scripts that want rows already there are
        # seeded from the fixture beside the script (the glob also matches
        # offconn.script, which reads the same fixture)
        rm -rf conncfg && mkdir -p conncfg
        case "$wsc" in
          *conn.script|*savestart.script|*treesel.script|*tabseldisc.script)
            cp ../test/conn/connections.ini conncfg/connections.ini ;;
        esac
        rm -rf conncfg/unsaved
        SQLO_CONFIG_DIR=conncfg LP_NUM_THREADS=2 \
        xvfb-run -a -s "-screen 0 1280x800x24" \
          ../headless --script ../$wsc --out shots > run.out 2>> err
        wrc=$?
        grep '^shot' run.out >> shots.hash
        if [ $wrc -ne 0 ]; then
            echo "FAIL worker $wk, $wsc: the run exited $wrc after $(grep -c '^shot' run.out) screenshots"
            grep -v '^{' run.out | tail -4
            exit 1
        fi
        if grep -q '^FAIL' run.out; then grep '^FAIL' run.out; exit 1; fi
    done
}

# --- launch, wait, assemble --------------------------------------------------
echo "session-par: $K workers, $N scripts, $TOTAL shots"
pids=""; wk=1
while [ $wk -le $K ]; do
    run_worker $wk "$(printf '%s' "$CHUNKS" | cut -d'|' -f$wk | sed 's/^ //')" &
    pids="$pids $!"
    wk=$((wk+1))
done
fail=0
for pid in $pids; do
    wait $pid || fail=1
done
if [ $fail -ne 0 ]; then
    echo "FAIL: a session worker died - see the FAIL line above and <build>/w<K>/err"
    exit 1
fi

# the hash file in battery order: the chunks are contiguous runs of the list,
# so w1..wK concatenated is the order test/shots.sha records
: > "$BUILD/shots.hash"
mkdir -p "$BUILD/shots"
wk=1
while [ $wk -le $K ]; do
    cat "$BUILD/w$wk/shots.hash" >> "$BUILD/shots.hash"
    if [ -d "$BUILD/w$wk/shots" ]; then
        for f in "$BUILD/w$wk/shots/"*.png; do
            [ -e "$f" ] && mv "$f" "$BUILD/shots/"
        done
    fi
    wk=$((wk+1))
done
echo "session-par: $(grep -c '^shot' "$BUILD/shots.hash") screenshots hashed"
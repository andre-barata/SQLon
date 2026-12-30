#!/bin/sh
# sqlserver tier - drive real SQL Server instances over TCP.
#
# The battery has compiled the TDS backend for a long time and never driven it, so
# everything believed about it came from the headers. This asks the servers.
#
# The rule throughout: a connection is not evidence. "It connected" answers neither
# "it encrypted" nor "it used protocol 7.2", so both are read off FreeTDS' own
# protocol dump (TDSDUMP), never from the return value of the call - a run that
# reports success without the wire agreeing is the failure mode this tier keeps
# running into.
#
#   A  encryption off / request / require, checked by handshake lines actually seen
#   B  protocol version pinned through the environment, checked against the wire
#   C  behaviour: result sets, return values, notices, mid-batch errors, parameters,
#      NULLs, and the binary types converted to text
#   D  types: which types each server generation actually has
#
# The fixture loads first, so "the table was not there" is never a product failure.
# The modern half of the fixture is expected to be refused by a 2000 server - the
# server being correct about varchar(max) at parse time - and the type suite asserts
# that answer instead of merely tolerating it.
#
# Servers come from SQLO_SQL_SERVERS as "host:password" pairs separated by spaces.
# With none given, or a host answering nothing on 1433, the tier skips: an absent
# server is not a failing test, and a suite that fails on a machine with no SQL
# Server is a suite that gets turned off.

set -e
cd "$(dirname "$0")/../.."

SERVERS=${SQLO_SQL_SERVERS:-}
if [ -z "$SERVERS" ]; then
  echo "sqlserver tier: SQLO_SQL_SERVERS not set - skipping."
  echo "  set it to space-separated host:password pairs, e.g."
  echo "  SQLO_SQL_SERVERS=10.0.0.1:pw 10.0.0.2:pw"
  exit 0
fi
# The build directory: the host triple's directory, the same detection the
# Makefile does. The Makefile always passes BUILD explicitly; this default is
# for standalone runs from the repository root.
if [ -n "${BUILD:-}" ]; then
    : # BUILD given - use it as-is
else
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
    BUILD=build/$os-$arch
fi
# The tier's own directory, so the script templates are found wherever the tier is
# invoked from - the Makefile runs it from the repository root.
SRCDIR=$(dirname "$0")
LOAD=$BUILD/sqlsrv_load
TEST=$BUILD/sqlsrv_test
OUT=${SQLO_SQL_OUT:-/tmp/sqlo_sqlsrv}
mkdir -p "$OUT"

fails=0
ran=0
REACH=""          # the servers whose fixture loaded, in order - G8's two

for spec in $SERVERS; do
    host=${spec%%:*} pass=${spec##*:}

    # Reachability is the connection itself, not a socket trick: /dev/tcp is a bash
    # feature and this runs under sh, which reported "no listener" for three servers
    # that were open - a false skip, worse than a false pass because it looks like
    # the tier ran.
    if ! $LOAD test/sqlserver/fixture.sql $host "$pass" >"$OUT/load.$host" 2>&1; then
        if grep -q "NO CONNECTION" "$OUT/load.$host"; then
            echo "$host: not reachable - skipping"
            continue
        fi
        echo "$host: FIXTURE FAILED (see $OUT/load.$host)"
        sed -n '1,6p' "$OUT/load.$host"; fails=$((fails+1)); continue
    fi
    # ---------------------------------------------------------------- fixture
    ran=$((ran+1))
    REACH="$REACH $host:$pass"
    echo "$host: fixture $(tail -1 "$OUT/load.$host")"
    $LOAD test/sqlserver/fixture-modern.sql $host "$pass" >"$OUT/loadm.$host" 2>&1 || true

    # ------------------------------------------------- A: encryption, off the wire
    # The three levels are checked as a set: the interesting fact is not any one of
    # them but whether they are consistent - a server that encrypts nothing under
    # `request` must refuse under `require`, else the level the user picked is
    # decoration. The TLS handshake lines in FreeTDS' own dump decide, never the
    # connect's return value.
    req_tls=0
    for lvl in off request require; do
        SQLO_TEST_ENC=$lvl TDSDUMP="$OUT/enc.$host.$lvl" $TEST $host "$pass" behaviour >"$OUT/encrun.$host.$lvl" 2>&1 || true
        tls=$(grep -c 'GNUTLS: level\|SSL routines' "$OUT/enc.$host.$lvl" 2>/dev/null || true)
        [ -n "$tls" ] || tls=0
        connected=ok
        grep -q "cannot connect" "$OUT/encrun.$host.$lvl" && connected=no
        printf '  A %-22s handshakes=%-4s connected=%-3s ' "encryption=$lvl" "$tls" "$connected"
        case $lvl in
            off)
                if [ "$tls" -ne 0 ]; then echo "FAIL (asked for nothing and encrypted anyway)"; fails=$((fails+1))
                elif [ "$connected" = no ]; then echo "FAIL (encryption off should still connect)"; fails=$((fails+1))
                else echo ok; fi ;;
            request)
                req_tls=$tls
                if [ "$connected" = no ]; then echo "FAIL (a request must never refuse a server)"; fails=$((fails+1))
                elif [ "$tls" -eq 0 ]; then echo "NOTICE (server took the request and encrypted nothing)";
                else echo ok; fi ;;
            require)
                # The pair, not the level: this is the case that would otherwise let a
                # server that cannot encrypt pass unnoticed at every level.
                if [ "$req_tls" -eq 0 ] && [ "$connected" = no ]; then
                    echo "ok (this server cannot encrypt, and says so when forced to)"
                elif [ "$req_tls" -eq 0 ] && [ "$connected" = ok ]; then
                    echo "FAIL (require connected to a server that encrypts nothing under request)"; fails=$((fails+1))
                elif [ "$connected" = no ]; then
                    echo "FAIL (require refused a server that does encrypt)"; fails=$((fails+1))
                elif [ "$tls" -eq 0 ]; then
                    echo "FAIL (require connected with no handshake on the wire)"; fails=$((fails+1))
                else echo ok; fi ;;
        esac
    done

    # ------------------------------------------- B: protocol version, off the wire
    for v in 7.0 7.1 7.2 7.3 7.4; do
        TDSDUMP="$OUT/ver.$host.$v" TDSVER=$v $TEST $host "$pass" behaviour >"$OUT/verrun.$host.$v" 2>&1 || true
        wire=$(grep -o 'Connecting with protocol version 7\.[0-9]' "$OUT/ver.$host.$v" 2>/dev/null | head -1 | awk '{print $NF}')
        printf '  B %-22s wire=%-5s ' "TDSVER=$v" "$wire"
        if [ "$wire" = "$v" ]; then echo ok
        elif [ -z "$wire" ]; then echo "FAIL (no protocol line: connection never reached the handshake)"; fails=$((fails+1))
        else echo "FAIL (asked $v, wire says $wire)"; fails=$((fails+1)); fi
    done

    # G: the program's own path, not the test harness's. Suites C-F drive dat_db.h
    # directly; a session's connection goes through ui_live_open, which opens the
    # database into a local and copies it into a slot - leaving dblib holding a
    # pointer to the local. A server message then writes through a returned stack
    # frame; that path is invisible to C-F, which
    # never move a connection between addresses.
    # The TDS build, deliberately not $BUILD/headless: the plain build answers "no SQL
    # Server backend", reports zero error messages, and this suite "passes" having
    # connected to nothing - the assertion below refuses that silence. Assign GUI
    # before first use: a name assigned after its first use is empty at that point,
    # which reported "not built" for the first server - and "skipped" hides a tier
    # that never ran.
    GUI=${SQLO_SQL_GUI:-$BUILD/headless-tds}
    XVFB=$(command -v xvfb-run || true)
    if [ -x "$GUI" ]; then
        # The checked-in file is a template: address, database and credentials come
        # from the server list this tier was pointed at, so the same file runs against
        # 2000, 2012 and 2025 without three copies to keep equal.
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/err2000.script" > "$OUT/g.script"
        # `|| true` because the exit code is the measurement: a run that dies is a
        # FAIL to report, not a reason to stop the tier before the report prints.
        # Xvfb because this is the real program with a real GL context: it needs a
        # display the way the desktop does, or the run "fails" for a reason that has
        # nothing to do with the connection.
        grc=0
        SQLO_CONFIG_DIR="$OUT/gcfg" $XVFB -a -s "-screen 0 900x600x24" \
            "$GUI" --script "$OUT/g.script" --out "$OUT/g" >"$OUT/g.$host" 2>&1 || grc=$?
        # The count, not the wording: the driver's sentence differs between builds,
        # and the failure guarded against is a loop, so an unbounded count is the
        # signal. A clean run reports the syntax error once or twice.
        errs=$(grep -c "TDS error" "$OUT/g.$host" 2>/dev/null || true)
        [ -n "$errs" ] || errs=0
        printf '  G %-22s exit=%-3s messages=%-3s ' "the app's own path, $host" "$grc" "$errs"
        if [ "$grc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $grc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 1" "$OUT/g.$host"; then
            echo "FAIL (the program never opened the connection - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/g.$host"; then
            echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/g.$host"))"; fails=$((fails+1))
        elif [ "$errs" -gt 4 ]; then echo "FAIL ($errs messages for one bad statement: the handler is looping)"; fails=$((fails+1))
        else echo "ok"; fi
    else
        echo "  G skipped: $GUI not built (needs the TDS build: make SQLO_TDS=1 headless)"
    fi

    # G2: the flow under test, on the app's own form: the Connect dialog names a
    # database, Connect lands the session there, and the one ask
    # answers rows instead of Invalid object name. The label is not evidence; the
    # result set is, and "Invalid object name" in the output is the failure.
    if [ -x "$GUI" ]; then
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/land.script" > "$OUT/l.script"
        lrc=0
        SQLO_CONFIG_DIR="$OUT/gcfg" $XVFB -a -s "-screen 0 1000x700x24" \
            "$GUI" --script "$OUT/l.script" --out "$OUT/l" >"$OUT/l.$host" 2>&1 || lrc=$?
        printf '  G2 %-21s exit=%-3s ' "the form's ask, $host" "$lrc"
        if [ "$lrc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $lrc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 1" "$OUT/l.$host"; then
            echo "FAIL (the connection never opened - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/l.$host"; then
            echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/l.$host"))"; fails=$((fails+1))
        elif grep -q "Invalid object name" "$OUT/l.$host"; then
            echo "FAIL (the session was not inside the database the form named)"; fails=$((fails+1))
        else echo "ok"; fi

        # G3: the same flow a person drives - the database combobox's
        # arrow opens the ask, the real list arrives from the server, the entry is
        # picked, Connect lands. Exercises the list worker on the connect path.
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/userflow.script" > "$OUT/u.script"
        urc=0
        SQLO_CONFIG_DIR="$OUT/ucfg" $XVFB -a -s "-screen 0 1000x700x24" \
            "$GUI" --script "$OUT/u.script" --out "$OUT/u" >"$OUT/u.$host" 2>&1 || urc=$?
        printf '  G3 %-21s exit=%-3s ' "the form's ask, $host" "$urc"
        if [ "$urc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $urc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 1" "$OUT/u.$host"; then
            echo "FAIL (the connection never opened - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/u.$host"; then
            echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/u.$host"))"; fails=$((fails+1))
        elif grep -q "Invalid object name" "$OUT/u.$host"; then
            echo "FAIL (the session was not inside the database the form named)"; fails=$((fails+1))
        else echo "ok"; fi

        # G4: the pointer path round 10 lost. The form's list is drawn above the
        # form's own buttons, and a press aimed at Connect landed inside the
        # list's rows and re-picked them - swapping the database the form held
        # for the row under the pointer. Driven the way a person drives it:
        # pick, look at the list once more, press Connect with the pointer. The
        # landing is the evidence, not the label.
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/dbbtn.script" > "$OUT/b.script"
        brc=0
        SQLO_CONFIG_DIR="$OUT/bcfg" $XVFB -a -s "-screen 0 1000x700x24" \
            "$GUI" --script "$OUT/b.script" --out "$OUT/b" >"$OUT/b.$host" 2>&1 || brc=$?
        printf '  G4 %-21s exit=%-3s ' "the pointer's press, $host" "$brc"
        if [ "$brc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $brc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 1" "$OUT/b.$host"; then
            echo "FAIL (the connection never opened - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/b.$host"; then
            echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/b.$host"))"; fails=$((fails+1))
        elif grep -q "Invalid object name" "$OUT/b.$host"; then
            echo "FAIL (the session was not inside the database the form named)"; fails=$((fails+1))
        else echo "ok"; fi

        # G6: the standing human simulator. After the form lands, walk every row
        # the pointer can touch in the explorer and, after EACH press, ask the
        # server where the tab's own connection is and compare with the label the
        # window shows. Browsing must not send USE [db] on the shared connection:
        # the walk notices on the press that causes it, by the server's answer,
        # not by a label.
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/hum.script" > "$OUT/h.script"
        hrc=0
        SQLO_CONFIG_DIR="$OUT/hcfg" $XVFB -a -s "-screen 0 1000x700x24" \
            "$GUI" --script "$OUT/h.script" --out "$OUT/h" >"$OUT/h.$host" 2>&1 || hrc=$?
        printf '  G6 %-21s exit=%-3s ' "the human's walk, $host" "$hrc"
        if [ "$hrc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $hrc)"; fails=$((fails+1))
        elif ! grep -q "humcheck:" "$OUT/h.$host"; then
            echo "FAIL (the walk never ran - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/h.$host"; then
            echo "FAIL (a gesture moved the session behind the labels: $(grep -m1 '^FAIL' "$OUT/h.$host"))"; fails=$((fails+1))
        else echo "ok"; fi

        # G7: hot exit's reconnect. A tab that typed while connected remembers
        # the connection; the connection is disconnected; F5 on the tab must
        # reopen it - the form pre-filled with everything the memory holds, the
        # password the one box it cannot - and run the query there. The server's
        # DB_NAME() is the evidence, not the window's label.
        sed -e "s/SQLOSERVER/$host/" -e "s/SQLODB/teste/" \
            -e "s/SQLOUSER/sa/" -e "s/SQLOPASS/$pass/" \
            "$SRCDIR/reconnect.script" > "$OUT/r.script"
        rrc=0
        SQLO_CONFIG_DIR="$OUT/rcfg" $XVFB -a -s "-screen 0 1000x700x24" \
            "$GUI" --script "$OUT/r.script" --out "$OUT/r" >"$OUT/r.$host" 2>&1 || rrc=$?
        printf '  G7 %-21s exit=%-3s ' "the reconnect, $host" "$rrc"
        if [ "$rrc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $rrc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 1" "$OUT/r.$host"; then
            echo "FAIL (the remembered connection never reopened - is $GUI a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/r.$host"; then
            echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/r.$host"))"; fails=$((fails+1))
        elif grep -q "Invalid object name" "$OUT/r.$host"; then
            echo "FAIL (the reconnected session was not in the database it remembers)"; fails=$((fails+1))
        else echo "ok"; fi
    fi

    # ------------------------------------------------------------- C and D
    $TEST $host "$pass" behaviour 2>&1 | sed "s/^/  C /" || fails=$((fails+1))
    $TEST $host "$pass" types     2>&1 | sed "s/^/  D /" || fails=$((fails+1))

    # E: the same fixture through dat_db.h - the only test in the tree that has met a
    # SQL Server, and the only one that can see a change to our own type mapping.
    OURS=$BUILD/sqlsrv_ours
    if [ -x "$OURS" ]; then
        # SQLO_TEST_CONF: the tier writes the same freetds.conf the program writes,
        # into this run's own directory. Without it this suite would keep passing on
        # the servers that never had the TLS-floor problem and say nothing about the
        # one that does - exactly how the 2012 failure survived every run until the
        # Windows binary was built.
        SQLO_TEST_CONF="$OUT/freetds.$host.conf" $OURS $host "$pass" 2>&1 | sed "s/^/  E /" || fails=$((fails+1))
    else
        echo "  E skipped: $OURS not built (needs -lsybdb and the sqlite object)"
    fi

    # F: the dialog's fields through dat_db.h, paired with the wire. Suite A proves
    # what the three levels do when dblib is driven directly; this proves the fields
    # the Connect dialog writes reach the same protocol, running our own dat_db_open
    # one level at a time under TDSDUMP and counting the handshakes that level
    # caused. Two independent answers must agree - the wire count and the server's
    # own view of its session. Either alone can be wrong: the wire count says nothing
    # about what our code asked for, the server's answer nothing about what reached it.
    if [ -x "$OURS" ]; then
        for lvl in off request require; do
            SQLO_TEST_CONF="$OUT/freetds.$host.conf" SQLO_TEST_ENC=$lvl TDSDUMP="$OUT/ours.$host.$lvl" "$OURS" $host "$pass" \
                >"$OUT/oursrun.$host.$lvl" 2>&1 || true
            tls=$(grep -c 'GNUTLS: level\|SSL routines' "$OUT/ours.$host.$lvl" 2>/dev/null || true)
            [ -n "$tls" ] || tls=0
            line=$(grep '^OURS ' "$OUT/oursrun.$host.$lvl" || true)
            opened=$(printf '%s' "$line" | sed -n 's/.*opened=\([01]\).*/\1/p')
            says=$(printf '%s' "$line" | sed -n 's/.*says=\(-\?[01]\).*/\1/p')
            printf '  F %-22s handshakes=%-4s opened=%-3s says=%-3s ' "our layer, $lvl" "$tls" "$opened" "$says"
            case $lvl in
                off)
                    if [ "$opened" != 1 ]; then echo "FAIL (encryption off should connect)"; fails=$((fails+1))
                    elif [ "$tls" -ne 0 ]; then echo "FAIL (asked for nothing and handshaked anyway)"; fails=$((fails+1))
                    elif [ "$says" = 1 ]; then echo "FAIL (server says encrypted, we asked for off)"; fails=$((fails+1))
                    else echo ok; fi ;;
                request)
                    if [ "$opened" != 1 ]; then echo "FAIL (a request must never refuse a server)"; fails=$((fails+1))
                    elif [ "$tls" -eq 0 ]; then echo "NOTICE (this server encrypts nothing, request included)"
                    elif [ "$says" = 1 ]; then echo "ok (session-level encryption)"
                    else echo "ok (login packet only - the session itself is not encrypted)"; fi ;;
                require)
                    if [ "$tls" -eq 0 ]; then
                        if [ "$opened" = 1 ]; then echo "FAIL (require connected with no handshake)"; fails=$((fails+1))
                        else echo "ok (this server cannot encrypt, and was refused)"; fi
                    elif [ "$opened" != 1 ]; then echo "FAIL (require refused a server that does encrypt)"; fails=$((fails+1))
                    elif [ "$says" != 1 ]; then echo "FAIL (handshake happened but the server says the session is not encrypted)"; fails=$((fails+1))
                    else echo ok; fi ;;
            esac
        done
        # A port with nothing on it must fail at our layer too - the box in the
        # dialog is only real if the number typed into it changes which socket is reached.
        SQLO_TEST_ENC=off SQLO_TEST_PORT=1444 "$OURS" $host "$pass" >"$OUT/oursport.$host" 2>&1 || true
        po=$(sed -n 's/.*opened=\([01]\).*/\1/p' "$OUT/oursport.$host" 2>/dev/null | head -1)
        printf '  F %-22s opened=%-3s ' "our layer, port 1444" "$po"
        if [ "$po" = 0 ]; then echo ok
        else echo "FAIL (a port with nothing listening was accepted)"; fails=$((fails+1)); fi
    fi
done

# G8: two servers, one after the other - the shape it pins on real metal: the
# Connect form addressed to the first server, re-addressed to the second, and
# the Database list the arrow brings back must be the second server's. It needs
# two reachable servers; with one or none it says so and moves on - an absent
# second server is not a failing test, the same rule the tier starts by.
GUI7=${GUI:-$BUILD/headless-tds}
XVFB7=${XVFB:-$(command -v xvfb-run || true)}
if [ -x "$GUI7" ] && [ -n "$XVFB7" ]; then
    ha=""; pa=""; hb=""; pb=""; first7=1
    for spec in $REACH; do
        h=${spec%%:*}; p=${spec##*:}
        if [ $first7 -eq 1 ]; then ha=$h; pa=$p; first7=0
        else hb=$h; pb=$p; break; fi
    done
    if [ -n "$hb" ]; then
        # the markers: one per server, so the two servers' answers can be told
        # apart. The same template, named by the substitution.
        sed -e "s/SQLOMARK/stale_a/" "$SRCDIR/stale2.sql" > "$OUT/marker.a.sql"
        sed -e "s/SQLOMARK/stale_b/" "$SRCDIR/stale2.sql" > "$OUT/marker.b.sql"
        $LOAD "$OUT/marker.a.sql" "$ha" "$pa" >"$OUT/marker.a" 2>&1 || true
        $LOAD "$OUT/marker.b.sql" "$hb" "$pb" >"$OUT/marker.b" 2>&1 || true
        sed -e "s/SQLOSERVERA/$ha/" -e "s/SQLOPASSA/$pa/" \
            -e "s/SQLOSERVERB/$hb/" -e "s/SQLOPASSB/$pb/" \
            -e "s/SQLOMARKA/stale_a/" -e "s/SQLOMARKB/stale_b/" \
            -e "s/SQLODB/teste/" -e "s/SQLOUSER/sa/" \
            "$SRCDIR/stale2.script" > "$OUT/s2.script"
        s2rc=0
        SQLO_CONFIG_DIR="$OUT/s2cfg" $XVFB7 -a -s "-screen 0 1000x700x24" \
            "$GUI7" --script "$OUT/s2.script" --out "$OUT/s2" >"$OUT/s2" 2>&1 || s2rc=$?
        printf '  G8 %-21s exit=%-3s ' "two servers, A then B" "$s2rc"
        if [ "$s2rc" -ne 0 ]; then echo "FAIL (the program did not finish: exit $s2rc)"; fails=$((fails+1))
        elif ! grep -q "stat nlive = 2" "$OUT/s2"; then
            echo "FAIL (the second connection never opened - is $GUI7 a TDS build?)"; fails=$((fails+1))
        elif grep -q "^FAIL" "$OUT/s2"; then
            echo "FAIL (the list crossed servers: $(grep -m1 '^FAIL' "$OUT/s2"))"; fails=$((fails+1))
        else echo "ok"; fi
    else
        echo "  G8 skipped: fewer than two reachable servers - the A-to-B walk needs two"
    fi
else
    echo "  G8 skipped: $GUI7 not built or no xvfb-run"
fi

# G5: server-free, once for the whole tier. The round-10 loss point without a
# server: the harness door populates the list as the worker's answer would, the
# database is picked, the list is re-opened, and Connect is pressed with the
# pointer. The button sits under the list's rows; the press belongs to the
# button, so the database the form holds must survive the press untouched.
GUI5=${GUI:-$BUILD/headless-tds}
XVFB5=${XVFB:-$(command -v xvfb-run || true)}
if [ -x "$GUI5" ] && [ -n "$XVFB5" ]; then
    br5=0
    SQLO_CONFIG_DIR="$OUT/p5cfg" $XVFB5 -a -s "-screen 0 1000x700x24" \
        "$GUI5" --script "$SRCDIR/dbpress.script" --out "$OUT/p5" >"$OUT/p5" 2>&1 || br5=$?
    printf '  G5 %-21s exit=%-3s ' "server-free press routing" "$br5"
    if [ "$br5" -ne 0 ]; then echo "FAIL (the program did not finish: exit $br5)"; fails=$((fails+1))
    elif grep -q "^FAIL" "$OUT/p5"; then
        echo "FAIL (the script asserted and the program disagreed: $(grep -m1 '^FAIL' "$OUT/p5"))"; fails=$((fails+1))
    else echo "ok"; fi
else
    echo "  G5 skipped: $GUI5 not built or no xvfb-run"
fi

echo
if [ "$ran" -eq 0 ]; then
    echo "sqlserver: no server reachable - the tier was skipped, not passed"
    exit 0
fi
echo "sqlserver: $ran server(s) driven, $fails failure(s)"
[ "$fails" -eq 0 ] || exit 1

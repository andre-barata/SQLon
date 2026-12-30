#!/usr/bin/env python3
"""
tools/winsmoke.py - the Windows pixel battery on a REAL Windows box, driven
over SSH from Linux.

The D3D11 baseline (test/shots-win-d3d11.sha) belongs to a real Windows
rasterizer - wine's d3d11 is plumbing-only, not pixels. This script replays the
same test/scripts battery as tools/winshots.sh, but instead of needing a POSIX
shell on the target it runs each step over SSH (cmd.exe is enough) and does the
orchestration here:

  1. upload build/win-x64/headless.exe (make build/win-x64/headless.exe),
     test/scripts/*.script,
     test/conn/connections.ini and test/args/seed.sql to the VM
     (default C:\\SQLon-test\\);
  2. replay the battery natively - one SSH exec per script, each with its own
     timeout guard - collecting the `shot ...` stdout lines and the per-run logs;
  3. fetch the shots and logs back to build/<host-triple>/shots-winvm/;
  4. if the baseline file exists, verify against it; if not, RECORD it
     (the first recording on the baseline machine).

Transport: the SSH plumbing (run/upload/download) sits behind a small
Transport interface with two backends, picked with --transport /
WINVM_TRANSPORT (default "auto"):

  paramiko  the ParamikoTransport (python3 -c "import paramiko");
  sshpass   the SshpassTransport - plain ssh/scp driven by /usr/bin/sshpass,
            with the password passed via the SSHPASS env var (sshpass -e),
            never on the argv.

Either backend works out of the box; no venv is required.

Credentials never live in this file: pass --password or set WINVM_PASSWORD
(likewise WINVM_HOST, WINVM_USER). The script refuses to run with no password
anywhere rather than carrying a default.

Scoping - the battery can be narrowed to the part a change could touch, via
the domain manifest test/scripts/domains.json (every battery script maps to
one or more domains; a script in no domain is an error this tool reports):

  --only <domain>[,<domain>...]   run just the scripts of those domains;
                                  verify compares the subset against the same
                                  shot names in the baseline.
  --auto                          pick the domains from the diff against the
                                  default branch (merge-base), or --base <ref>:
                                  src/ui_conn.h -> conn, src/ui_grid.h and
                                  src/ui_edit.h -> grid, src/ui_modal.h ->
                                  dialog, src/editor.h -> editor, libs/engine/,
                                  src/gpu/ and res/ -> the full battery,
                                  test/scripts/* -> the changed scripts'
                                  domains, docs-only -> nothing to run (exit 0).
                                  Anything else under src/ or libs/ runs the
                                  full battery - when in doubt, run everything.
  --dry-run                       print the selection (domains, scripts, and
                                  for --auto the per-file reasons) and exit
                                  without touching the VM or needing credentials.
  --jobs N                        replay N scripts at a time on the VM, each in
                                  its own working directory (C:\\SQLon-test\\job0
                                  ... jobN-1) with its own conncfg and its own
                                  copy of seed.db; default min(cpu_count, 6).
                                  Hashes are assembled in battery order (the
                                  order the baseline was recorded in), whatever
                                  order the runs finish in; a failing or timing-
                                  out script does not stop the others - all
                                  results are reported, then the same exit-code
                                  semantics apply. --jobs 1 keeps the classic
                                  single-directory serial shape exactly.

Usage (repo root):
  python3 tools/winsmoke.py                 # full battery: verify if baseline exists, else record
  python3 tools/winsmoke.py --mode record   # force record (full battery only)
  python3 tools/winsmoke.py --mode verify   # force verify (fails if no baseline)
  python3 tools/winsmoke.py --only conn     # just the connect-domain scripts
  python3 tools/winsmoke.py --auto          # domains from the diff vs the default branch
  python3 tools/winsmoke.py --auto --base HEAD~5 --dry-run
  python3 tools/winsmoke.py --jobs 4        # four scripts at a time on the VM
  python3 tools/winsmoke.py --transport sshpass --mode verify
  WINVM_PASSWORD=... python3 tools/winsmoke.py --host 172.29.0.102

Exit codes: 0 ok; 1 mismatch / harness FAIL; 2 timeout (killed remotely);
3 setup or transfer failure.
"""
import argparse
import getpass
import json
import os
import platform
import posixpath
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def host_triple():
    """The host triple, same detection as the Makefile and winshots.sh: the
    local run folder lands under build/<os>-<arch>/ beside the binaries."""
    system = platform.system().lower()
    osname = {"darwin": "macos", "windows": "win"}.get(system, system)
    machine = platform.machine().lower()
    arch = {"x86_64": "x64", "amd64": "x64", "aarch64": "arm64", "arm64": "arm64"}.get(machine, machine)
    return "%s-%s" % (osname, arch)

# Keep in sync with SCRIPTS in tools/winshots.sh / the Makefile.
SCRIPTS = [
    "session.script", "file.script", "pick.script", "conn.script",
    "font.script", "mm.script", "box.script", "res.script",
    "grid.script", "strip.script", "page.script",
    "drag.script", "go.script", "stmt.script", "msg.script", "tmpl.script",
    "hud.script", "links.script", "offconn.script", "treesel.script", "tabsel.script", "tabseldisc.script",
    "freshstart.script", "savestart.script", "diskproof.script",
    "connfile.script",
    "sqltree.script", "xcross.script", "staledb.script", "explorerux.script", "autotab.script", "dpi.script", "repl.script", "closeall.script",
]
ARG_SCRIPT = "args.script"      # the argv startup run, last in the battery
MANIFEST_DEFAULT = "test/scripts/domains.json"
PER_SCRIPT_TIMEOUT = 180        # seconds per script run
TOTAL_TIMEOUT = 1500            # whole battery guard (bounds run starts;
                                # a run already going is bounded by
                                # PER_SCRIPT_TIMEOUT)
CAFE_SQL = b"SELECT * FROM Person;\n"   # the é file, byte-exact: same content
                                # winshots.sh writes with \303\251

_print_lock = threading.Lock()

def log(msg):
    with _print_lock:
        print(msg, flush=True)

def fail(msg, code=1):
    log("FAIL: " + msg)
    sys.exit(code)

# --------------------------------------------------------------------------
# the domain manifest (test/scripts/domains.json)
# --------------------------------------------------------------------------

def battery_scripts():
    """Every script the battery replays, in the order the baseline records."""
    return SCRIPTS + [ARG_SCRIPT]

def load_manifest(path):
    full = os.path.join(REPO, path)
    try:
        with open(full) as f:
            m = json.load(f)
    except Exception as ex:
        fail("cannot load the domain manifest %s: %s" % (path, ex), 3)
    errs = []
    domains = m.get("domains")
    scripts = m.get("scripts")
    if not isinstance(domains, list) or not domains:
        errs.append("manifest has no non-empty 'domains' list")
        domains = []
    if not isinstance(scripts, dict):
        errs.append("manifest has no 'scripts' object")
        scripts = {}
    for sc in battery_scripts():
        entry = scripts.get(sc)
        if entry is None:
            errs.append("%s is in no domain - add it to %s" % (sc, path))
            continue
        ds = entry.get("domains")
        if not isinstance(ds, list) or not ds:
            errs.append("%s has an empty 'domains' list" % sc)
        else:
            bad = [d for d in ds if d not in domains]
            if bad:
                errs.append("%s names unknown domain(s) %s" % (sc, ", ".join(bad)))
        if not isinstance(entry.get("ini"), bool):
            errs.append("%s has no boolean 'ini' flag" % sc)
    for sc in scripts:
        if sc not in battery_scripts():
            errs.append("%s is not a battery script - the manifest maps the "
                        "battery, not every file in test/scripts" % sc)
    if errs:
        fail("domain manifest %s is broken:\n  %s" % (path, "\n  ".join(errs)), 3)
    return m

def select_scripts(manifest, domains):
    """The battery scripts whose domains intersect `domains`, battery order."""
    want = set(domains)
    return [sc for sc in battery_scripts()
            if want & set(manifest["scripts"][sc]["domains"])]

def specs_for(manifest, selection):
    return [{"name": sc,
             "rel": "test/scripts/" + sc,
             "ini": bool(manifest["scripts"][sc]["ini"]),
             "is_args": sc == ARG_SCRIPT}
            for sc in selection]

# --------------------------------------------------------------------------
# --auto: changed files -> domains
# --------------------------------------------------------------------------

def map_source_file(path, manifest):
    """-> (kind, detail): kind is "domains" | "full" | "nothing"."""
    m = re.match(r"^test/scripts/([^/]+\.script)$", path)
    if m:
        name = m.group(1)
        if name in manifest["scripts"]:
            return ("domains", manifest["scripts"][name]["domains"],
                    "battery script -> its own domains")
        return ("full", None,
                "script %s is not in the manifest - running the full battery; "
                "add it to %s" % (name, MANIFEST_DEFAULT))
    if path.startswith("test/conn/"):
        return ("domains", ["conn"], "connection fixture -> conn")
    if path.startswith("test/args/"):
        return ("domains", ["args"], "argv fixture -> args")
    if re.match(r"^test/shots.*\.sha$", path):
        return ("full", None, "pixel baseline changed -> the full battery")
    if path == "Makefile":
        return ("full", None, "the battery is defined here -> full battery")
    if path == "src/ui_conn.h":
        return ("domains", ["conn"], "connect form")
    if path in ("src/ui_grid.h", "src/ui_edit.h"):
        return ("domains", ["grid"], "results grid")
    if path == "src/ui_modal.h":
        return ("domains", ["dialog"], "modal boxes")
    if path == "src/editor.h":
        return ("domains", ["editor"], "editor")
    if path.startswith("libs/engine/") or path.startswith("src/gpu/") \
            or path.startswith("res/"):
        return ("full", None, "engine/GPU/text/resources feed every shot")
    if re.search(r"\.md$", path) or path.startswith(("docs/", ".pi/", ".agent/")) \
            or path in ("LICENSE", ".gitignore"):
        return ("nothing", None, "docs only")
    return ("full", None, "unmapped file - the safe default is the full battery")

def git(*args):
    return subprocess.run(["git"] + list(args), cwd=REPO,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True)

def resolve_base(explicit):
    """The ref --auto diffs against: --base, else the default branch."""
    if explicit:
        if git("rev-parse", "--verify", explicit + "^{}").returncode != 0:
            fail("--base %r is not a known ref" % explicit, 3)
        return explicit, "explicit --base"
    for ref in ("origin/HEAD", "origin/master", "origin/main", "master", "main"):
        if git("rev-parse", "--verify", ref + "^{}").returncode == 0:
            return ref, "default branch"
    fail("no default branch ref found (tried origin/HEAD, origin/master, "
         "origin/main, master, main) - pass --base <ref>", 3)

def changed_files(base):
    """Files changed between the merge-base with `base` and the working tree."""
    mb = git("merge-base", base, "HEAD")
    if mb.returncode != 0:
        fail("git merge-base %s HEAD failed: %s" % (base, mb.stderr.strip()), 3)
    d = git("diff", "--name-only", mb.stdout.strip())
    if d.returncode != 0:
        fail("git diff --name-only failed: %s" % d.stderr.strip(), 3)
    return mb.stdout.strip(), [l for l in d.stdout.splitlines() if l.strip()]

def resolve_selection(manifest, args):
    """-> (selection, note_lines). Exits for the docs-only / nothing-to-run
    cases with 0, and for broken input with 3."""
    if args.only and args.auto:
        fail("--only and --auto are mutually exclusive", 3)
    if args.auto:
        base, how = resolve_base(args.base)
        mb, files = changed_files(base)
        log("--auto: %s %s, merge-base %s, %d changed file(s)"
            % (base, how, mb[:12], len(files)))
        domains, full, notes = set(), False, []
        for f in files:
            kind, detail, why = map_source_file(f, manifest)
            if kind == "domains":
                domains.update(detail)
                notes.append("  %s -> %s (%s)" % (f, ", ".join(detail), why))
            elif kind == "full":
                full = True
                notes.append("  %s -> FULL battery (%s)" % (f, why))
            else:
                notes.append("  %s -> nothing (%s)" % (f, why))
        for n in notes:
            log(n)
        if full:
            return battery_scripts(), ["--auto picked the FULL battery"]
        if not domains:
            log("nothing to run: the change is docs-only (or otherwise outside "
                "the battery's reach)")
            sys.exit(0)
        sel = select_scripts(manifest, sorted(domains))
        if not sel:
            fail("--auto resolved domains %s to no battery script" % sorted(domains), 3)
        return sel, ["--auto picked domains [%s]" % ", ".join(sorted(domains))]
    if args.only:
        domains = [d.strip() for d in args.only.split(",") if d.strip()]
        if not domains:
            fail("--only names no domain", 3)
        unknown = [d for d in domains if d not in manifest["domains"]]
        if unknown:
            fail("unknown domain(s): %s (known: %s)"
                 % (", ".join(unknown), ", ".join(manifest["domains"])), 3)
        sel = select_scripts(manifest, domains)
        if not sel:
            fail("--only %s selected no battery script" % args.only, 3)
        return sel, ["--only domains [%s]" % ", ".join(domains)]
    return battery_scripts(), ["full battery (no scoping flags)"]

# --------------------------------------------------------------------------
# transport backends
# --------------------------------------------------------------------------

class Transport:
    """The whole SSH surface the battery needs: mkdir/rm/rmtree, put/write/
    get, listdir, and one command exec with a timeout. Remote paths are
    slash-separated everywhere; each backend translates as its side requires."""

    def connect(self):
        raise NotImplementedError

    def mkdir(self, path):            # no error if it already exists
        raise NotImplementedError

    def rm(self, path):               # no error if it does not exist
        raise NotImplementedError

    def rmtree(self, path):           # no error if it does not exist
        raise NotImplementedError

    def put(self, local, remote):     # overwrite any existing remote file
        raise NotImplementedError

    def write(self, remote, data):    # write exact bytes to a remote file
        raise NotImplementedError

    def listdir(self, path):          # -> [names]
        raise NotImplementedError

    def get(self, remote, local):
        raise NotImplementedError

    def run(self, cmd, timeout):      # -> (rc, stdout_bytes, stderr_bytes);
        raise NotImplementedError     #    rc is None if the timeout killed it

    def close(self):
        pass


class ParamikoTransport(Transport):
    def __init__(self, host, port, user, password):
        self.host, self.port, self.user, self.password = host, port, user, password

    def connect(self):
        import paramiko
        self.paramiko = paramiko
        cli = paramiko.SSHClient()
        cli.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        try:
            cli.connect(self.host, self.port, self.user, self.password, timeout=15)
        except Exception as ex:
            raise RuntimeError("ssh connect failed: %s" % ex)
        self.cli = cli
        self.sftp = cli.open_sftp()

    def _rmtree(self, path):
        try:
            entries = self.sftp.listdir_attr(path)
        except IOError:
            return
        for e in entries:
            p = posixpath.join(path, e.filename)
            if e.st_mode is not None and (e.st_mode & 0o170000) == 0o040000:
                self._rmtree(p)
                self.sftp.rmdir(p)
            else:
                self.sftp.remove(p)

    def mkdir(self, path):
        try:
            self.sftp.mkdir(path)
        except IOError:
            pass

    def rm(self, path):
        try:
            self.sftp.remove(path)
        except IOError:
            pass

    def rmtree(self, path):
        self._rmtree(path)

    def put(self, local, remote):
        """sftp.put over an existing file fails with a generic 'Failure' on the
        Windows OpenSSH server, so remove first (put is the only writer here)."""
        self.rm(remote)
        self.sftp.put(local, remote)

    def write(self, remote, data):
        with self.sftp.open(remote, "wb") as f:
            f.write(data)

    def listdir(self, path):
        return self.sftp.listdir(path)

    def get(self, remote, local):
        self.sftp.get(remote, local)

    def run(self, cmd, timeout):
        """One cmd.exe exec; returns (rc, stdout, stderr). Kills on timeout."""
        _, so, se = self.cli.exec_command(cmd, timeout=timeout)
        ch = so.channel
        end = time.time() + timeout
        out, err = [], []
        while True:
            if ch.recv_ready():
                out.append(ch.recv(65536))
            elif ch.recv_stderr_ready():
                err.append(ch.recv_stderr(65536))
            elif ch.exit_status_ready() and not ch.recv_ready():
                break
            elif time.time() > end:
                ch.close()
                return None, b"".join(out), b"".join(err)
            else:
                time.sleep(0.05)
        rc = ch.recv_exit_status()
        return rc, b"".join(out), b"".join(err)

    def close(self):
        try:
            self.sftp.close()
            self.cli.close()
        except Exception:
            pass


class SshpassTransport(Transport):
    """Plain ssh/scp driven by sshpass. The password goes through the SSHPASS
    environment variable (sshpass -e), never on the argv. Every remote
    operation is a cmd.exe invocation or an scp transfer."""

    def __init__(self, host, port, user, password):
        self.host, self.port, self.user, self.password = host, port, user, password
        self.env = dict(os.environ)
        self.env["SSHPASS"] = password

    def _w(self, path):
        """slash path -> windows backslash path for cmd.exe built-ins"""
        return path.replace("/", "\\")

    @property
    def _target(self):
        return "%s@%s" % (self.user, self.host)

    def _port_arg(self, cmd):
        return ["-p", str(self.port)] if self.port != 22 else []

    def connect(self):
        # one cheap exec proves the credentials and the shell work
        rc, _, err = self.run("ver", 20)
        if rc is None:
            raise RuntimeError("ssh connect timed out")
        if rc != 0:
            raise RuntimeError("ssh connect failed (rc=%s): %s" % (
                rc, err.decode("utf-8", "replace").strip()[:200]))

    def mkdir(self, path):
        self.run('mkdir "%s"' % self._w(path), 30)   # fails if it exists - fine

    def rm(self, path):
        self.run('del /q "%s"' % self._w(path), 30)

    def rmtree(self, path):
        self.run('rmdir /s /q "%s"' % self._w(path), 60)

    def put(self, local, remote):
        self.rm(remote)
        self._scp([local], remote, up=True)

    def write(self, remote, data):
        fd, tmp = tempfile.mkstemp()
        try:
            with os.fdopen(fd, "wb") as f:
                f.write(data)
            self.put(tmp, remote)
        finally:
            os.unlink(tmp)

    def listdir(self, path):
        rc, out, _ = self.run('dir /b "%s"' % self._w(path), 30)
        if rc != 0:
            raise IOError("dir failed for %s" % path)
        return [l.strip() for l in
                out.decode("utf-8", "replace").replace("\r\n", "\n").splitlines()
                if l.strip()]

    def get(self, remote, local):
        self._scp([remote], local, up=False)

    def _scp(self, items, dest, up):
        cmd = (["sshpass", "-e", "scp", "-q"] + self._port_arg([]) +
               ["-o", "StrictHostKeyChecking=accept-new",
                "-o", "ConnectTimeout=15", "-o", "LogLevel=ERROR"])
        if up:
            cmd += items + ["%s:%s" % (self._target, dest)]
        else:
            cmd += ["%s:%s" % (self._target, items[0]), dest]
        p = subprocess.run(cmd, env=self.env, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=300)
        if p.returncode != 0:
            raise RuntimeError("scp failed (rc=%d): %s" % (
                p.returncode, p.stderr.decode("utf-8", "replace").strip()[:200]))

    def run(self, cmd, timeout):
        argv = (["sshpass", "-e", "ssh"] + self._port_arg([]) +
                ["-o", "StrictHostKeyChecking=accept-new",
                 "-o", "ConnectTimeout=15", "-o", "LogLevel=ERROR",
                 self._target, cmd])
        try:
            p = subprocess.run(argv, env=self.env, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=timeout)
        except subprocess.TimeoutExpired:
            # same contract as the paramiko backend: rc None means killed
            return None, b"", b""
        return p.returncode, p.stdout, p.stderr


def make_transport(kind, host, user, password):
    if kind == "auto":
        kind = "paramiko" if _can_import("paramiko") else "sshpass"
    if kind == "paramiko":
        if not _can_import("paramiko"):
            fail("transport=paramiko but paramiko is not importable with %s - "
                 "use --transport sshpass" % sys.executable, 3)
        return ParamikoTransport(host, 22, user, password)
    if kind == "sshpass":
        if not shutil.which("sshpass"):
            fail("transport=sshpass but sshpass is not on PATH", 3)
        return SshpassTransport(host, 22, user, password)
    fail("unknown transport %r (paramiko|sshpass|auto)" % kind, 3)

def _can_import(mod):
    try:
        __import__(mod)
        return True
    except ImportError:
        return False

# --------------------------------------------------------------------------
# the replay
# --------------------------------------------------------------------------

def winpath(slash_path):
    """slash path -> backslash path, for cmd.exe built-ins (copy/rmdir)."""
    return slash_path.replace("/", "\\")

def exe_cmd(spec, workdir, R, RWIN):
    """The cmd.exe line that replays one script from its working directory."""
    env = 'set "SQLO_CONFIG_DIR=conncfg" && '
    if spec["is_args"]:
        # relative paths on purpose: args.script asserts the argument strings it
        # was handed ("../test/args/seed.sql"), exactly as winshots.sh passes them
        return ('cd /d %s && %s%s --script ../test/scripts/args.script '
                '--out shots --db files/seed.db ../test/args/seed.sql '
                '"args/caf\xe9.sql" ../test/args/seed.sql args/nope.sql args'
                % (workdir, env, RWIN + "/headless-win.exe"))
    return 'cd /d %s && %s%s --script %s --out shots' % (
        workdir, env, RWIN + "/headless-win.exe", R + "/" + spec["rel"])

def classify(rc, text):
    """-> status string for one run's outcome."""
    if rc is None:
        return "timeout"
    if rc != 0:
        return "exit %d" % rc
    if any(l.startswith("FAIL") for l in text.splitlines()):
        return "harness FAIL"
    return "ok"

def shot_lines(text):
    return [l for l in text.splitlines() if l.startswith("shot ")]

def seed_run(t, workdir, R):
    """The database the session's scripts share, made through the application
    itself, exactly as winshots.sh and the Makefile's run_session do. Failures
    here are setup failures and stop the battery."""
    t.mkdir(workdir)
    t.mkdir(workdir + "/files")
    t.mkdir(workdir + "/conncfg")
    cmd = ('cd /d %s && set "SQLO_CONFIG_DIR=conncfg" && %s/headless-win.exe '
           '--db files/seed.db --script ../test/scripts/seeddb.script '
           '--out run_seedshots') % (workdir, R)
    rc, out, err = t.run(cmd, PER_SCRIPT_TIMEOUT)
    if rc is None:
        fail("seed run: TIMEOUT (killed)", 2)
    text = out.decode("utf-8", "replace")
    if rc != 0 or any(l.startswith("FAIL") for l in text.splitlines()):
        fail("seed run: rc=%s\n%s" % (rc, text[-800:]))
    log("  [seed]        files/seed.db made through the app")

def run_serial(t, specs, R, RWIN, t0):
    """The classic shape: one working directory (OUT), the seed run once inside
    it, conncfg refreshed before every script, per-script reset of conncfg only
    (files/, conndb/ and build/ accumulate, exactly as tools/winshots.sh does).
    Every run is attempted even after a failure; all results are reported."""
    OUT = R + "/out"
    try:
        t.rmtree(OUT)
    except Exception:
        pass
    t.mkdir(OUT)
    # the scratch folders the battery names relatively (winshots.sh: "mkdir -p
    # files"); SQLite writes into files/ but does not create it
    for d in ("/files", "/conndb", "/args", "/build", "/build/files", "/conncfg"):
        t.mkdir(OUT + d)
    seed_run(t, OUT, R)

    results = []
    for i, spec in enumerate(specs, 1):
        if time.time() - t0 > TOTAL_TIMEOUT:
            # the whole-battery guard: stop starting runs; main() turns the
            # skipped markers into the timeout exit code
            for rest in specs[i - 1:]:
                results.append({"name": rest["name"],
                                "status": "skipped: total timeout",
                                "shots": [], "tail": "", "elapsed": 0.0})
            break
        if spec["is_args"]:
            t.rmtree(OUT + "/args"); t.mkdir(OUT + "/args")
            t.rm(OUT + "/args/caf\xe9.sql")
            t.write(OUT + "/args/caf\xe9.sql", CAFE_SQL)
        # fresh conncfg per script, like winshots.sh
        t.rmtree(OUT + "/conncfg")
        t.mkdir(OUT + "/conncfg")
        if spec["ini"]:
            t.put(os.path.join(REPO, "test/conn/connections.ini"),
                  OUT + "/conncfg/connections.ini")
        te = time.time()
        rc, out, err = t.run(exe_cmd(spec, OUT, R, RWIN), PER_SCRIPT_TIMEOUT)
        text = out.decode("utf-8", "replace").replace("\r\n", "\n")
        status = classify(rc, text)
        results.append({"name": spec["name"], "status": status,
                        "shots": shot_lines(text), "tail": text,
                        "elapsed": time.time() - te})
        log("  [%2d/%d] %-14s %3d shots  %-12s (%.0fs elapsed)" % (
            i, len(specs), spec["name"], len(results[-1]["shots"]), status,
            time.time() - t0))
    return results

def run_parallel(t_main, specs, jobs, R, RWIN, t0, transport_args):
    """--jobs N: each slot is its own working directory (R/jobN) with its own
    conncfg and its own copy of seed.db, reset before every run, so runs cannot
    see each other's state. The seed database is made once (R/seed) and copied
    in. Results are keyed by script name; the caller assembles them in battery
    order, whatever order the runs finish in."""
    SEED = R + "/seed"
    try:
        t_main.rmtree(SEED)
    except Exception:
        pass
    seed_run(t_main, SEED, R)
    for i in range(jobs):
        try:
            t_main.rmtree(R + "/job%d" % i)
        except Exception:
            pass

    results = {}          # name -> result dict
    job_dirs = {}         # slot -> remote dir
    lock = threading.Lock()

    def worker(slot, slot_specs):
        J = R + "/job%d" % slot
        job_dirs[slot] = J
        try:
            t = make_transport(*transport_args)
            t.connect()
        except Exception as ex:
            with lock:
                for spec in slot_specs:
                    results[spec["name"]] = {"name": spec["name"],
                                             "status": "setup: %s" % ex,
                                             "shots": [], "tail": "", "elapsed": 0.0}
            return
        try:
            t.mkdir(J)
            for spec in slot_specs:
                if time.time() - t0 > TOTAL_TIMEOUT:
                    with lock:
                        results[spec["name"]] = {
                            "name": spec["name"],
                            "status": "skipped: total timeout",
                            "shots": [], "tail": "", "elapsed": 0.0}
                    continue
                # one batched cmd.exe resets this run's world: fresh conncfg /
                # conndb / build / files, a fresh copy of the seed db, the ini
                # fixture for the scripts that need one, and the args fixture
                # for the argv run. rmdir on a missing folder errors but the
                # & chain carries on.
                parts = ["cd /d %s" % winpath(J),
                         "rmdir /s /q conncfg", "rmdir /s /q conndb",
                         "rmdir /s /q build", "rmdir /s /q files",
                         "mkdir conncfg", "mkdir conndb", "mkdir build",
                         "mkdir build\\files", "mkdir files",
                         "copy /y %s\\files\\seed.db files\\seed.db" % winpath(SEED)]
                if spec["is_args"]:
                    parts += ["rmdir /s /q args", "mkdir args"]
                if spec["ini"]:
                    parts += ["copy /y %s\\test\\conn\\connections.ini "
                              "conncfg\\connections.ini" % winpath(R)]
                rc, _, err = t.run(" & ".join(parts), 90)
                if rc != 0:
                    with lock:
                        results[spec["name"]] = {
                            "name": spec["name"],
                            "status": "setup: reset failed rc=%s %s" % (
                                rc, err.decode("utf-8", "replace").strip()[:200]),
                            "shots": [], "tail": "", "elapsed": 0.0}
                    continue
                if spec["is_args"]:
                    t.write(J + "/args/caf\xe9.sql", CAFE_SQL)
                te = time.time()
                rc, out, err = t.run(exe_cmd(spec, J, R, RWIN), PER_SCRIPT_TIMEOUT)
                text = out.decode("utf-8", "replace").replace("\r\n", "\n")
                status = classify(rc, text)
                with lock:
                    results[spec["name"]] = {"name": spec["name"], "status": status,
                                             "shots": shot_lines(text), "tail": text,
                                             "elapsed": time.time() - te}
                    log("  [job%d] %-14s %3d shots  %-12s (%.0fs elapsed)" % (
                        slot, spec["name"], len(results[spec["name"]]["shots"]),
                        status, time.time() - t0))
        finally:
            t.close()

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futs = [pool.submit(worker, i, specs[i::jobs]) for i in range(jobs)]
        for f in futs:
            try:
                f.result()
            except Exception as ex:   # worker guards itself; belt and braces
                log("warn: job worker crashed: %s" % ex)

    ordered = []
    for spec in specs:
        r = results.get(spec["name"])
        if r is None:   # should not happen; every path above records a result
            r = {"name": spec["name"], "status": "setup: no result recorded",
                 "shots": [], "tail": "", "elapsed": 0.0}
        ordered.append(r)
    return ordered, job_dirs

def fetch_shots(t, remote_dirs, shots_dir):
    """Fetch every job dir's shots into one flat folder; shot names are unique
    across the battery (284 of them, no duplicates), so merging is safe."""
    os.makedirs(shots_dir, exist_ok=True)
    got = 0
    for d in remote_dirs:
        try:
            names = t.listdir(d + "/shots")
        except Exception as ex:
            log("warn: no shots folder in %s (%s)" % (d, ex))
            continue
        for name in names:
            try:
                t.get(d + "/shots/" + name, os.path.join(shots_dir, name))
                got += 1
            except Exception as ex:
                log("warn: could not fetch %s/%s: %s" % (d, name, ex))
    log("%d shots fetched to %s" % (got, os.path.relpath(shots_dir, REPO)))

# --------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", default=os.environ.get("WINVM_HOST"))
    ap.add_argument("--user", default=os.environ.get("WINVM_USER", "Administrator"))
    ap.add_argument("--password", default=os.environ.get("WINVM_PASSWORD"))
    ap.add_argument("--transport", default=os.environ.get("WINVM_TRANSPORT", "auto"),
                    choices=["auto", "paramiko", "sshpass"],
                    help="SSH backend (default auto: paramiko if importable, "
                         "else sshpass)")
    ap.add_argument("--remote", default=r"C:\SQLon-test",
                    help="remote working directory (default C:\\SQLon-test)")
    ap.add_argument("--exe", default="build/win-x64/headless.exe",
                    help="the Windows headless binary (make build/win-x64/headless.exe)")
    ap.add_argument("--baseline", default="test/shots-win-d3d11.sha")
    ap.add_argument("--out", default="build/%s/shots-winvm" % host_triple(),
                    help="local folder the shots/logs land in "
                         "(default: the host triple's directory)")
    ap.add_argument("--mode", choices=["auto", "record", "verify"], default="auto")
    ap.add_argument("--only", default=None, metavar="DOMAIN[,DOMAIN...]",
                    help="run only the battery scripts of these domains "
                         "(see test/scripts/domains.json)")
    ap.add_argument("--auto", action="store_true",
                    help="pick the domains from the diff against the default "
                         "branch (or --base)")
    ap.add_argument("--base", default=None, metavar="REF",
                    help="the ref --auto diffs against (default: the default "
                         "branch)")
    ap.add_argument("--dry-run", action="store_true",
                    help="print the selection and exit; no VM, no credentials")
    ap.add_argument("--jobs", default=None, type=int, metavar="N",
                    help="replay N scripts at a time on the VM "
                         "(default: min(cpu_count, 6))")
    ap.add_argument("--manifest", default=MANIFEST_DEFAULT,
                    help="the domain manifest (default test/scripts/domains.json)")
    args = ap.parse_args()

    manifest = load_manifest(args.manifest)
    selection, sel_note = resolve_selection(manifest, args)
    specs = specs_for(manifest, selection)
    full_battery = len(selection) == len(battery_scripts())

    jobs = args.jobs
    if jobs is None:
        jobs = max(1, min(os.cpu_count() or 1, 6))
    if jobs < 1:
        fail("--jobs must be >= 1", 3)
    jobs = min(jobs, len(specs))

    log("selection: %s" % "; ".join(sel_note))
    log("  %d of %d battery scripts, %d job(s):" % (len(specs), len(battery_scripts()), jobs))
    for spec in specs:
        log("    %-16s domains: %s%s" % (
            spec["name"],
            ", ".join(manifest["scripts"][spec["name"]]["domains"]),
            "  [ini fixture]" if spec["ini"] else ""))

    if args.dry_run:
        log("dry run: nothing executed")
        sys.exit(0)

    if not args.host:
        fail("no host - --host or WINVM_HOST", 3)
    if not args.password:
        fail("no password - --password or WINVM_PASSWORD (never hardcode it)", 3)

    exe_local = os.path.join(REPO, args.exe)
    if not os.path.isfile(exe_local):
        fail("%s missing - run 'make build/win-x64/headless.exe' first" % args.exe, 3)
    baseline_local = os.path.join(REPO, args.baseline)
    out_local = os.path.join(REPO, args.out)

    mode = args.mode
    if mode == "auto":
        mode = "verify" if os.path.isfile(baseline_local) else "record"
        if mode == "record":
            log("no %s baseline yet - this run RECORDS the baseline" % args.baseline)
    if mode == "verify" and not os.path.isfile(baseline_local):
        fail("no %s baseline - run with --mode record first" % args.baseline, 1)
    if mode == "record" and not full_battery:
        fail("recording needs the full battery - drop --only/--auto (or pick "
             "everything); a subset would write a baseline the full battery "
             "cannot verify against", 3)

    R = args.remote.replace("\\", "/")
    RWIN = args.remote

    log("connecting to %s@%s via %s ..." % (args.user, args.host, args.transport))
    t = make_transport(args.transport, args.host, args.user, args.password)
    try:
        t.connect()
    except Exception as ex:
        fail(str(ex), 3)

    t0 = time.time()

    # ---- (a) upload -------------------------------------------------------
    log("uploading harness + scripts to %s" % RWIN)
    try:
        for d in ("", "/test", "/test/scripts", "/test/args", "/test/conn", "/out"):
            t.mkdir(R + d)
        t.put(exe_local, R + "/headless-win.exe")
        for sc in battery_scripts() + ["seeddb.script"]:
            t.put(os.path.join(REPO, "test/scripts", sc),
                  R + "/test/scripts/" + sc)
        t.put(os.path.join(REPO, "test/args/seed.sql"), R + "/test/args/seed.sql")
        # the connections.ini fixture, where the parallel jobs' `copy` can reach
        # it (the serial path puts it per-run, as before)
        t.put(os.path.join(REPO, "test/conn/connections.ini"),
              R + "/test/conn/connections.ini")
        t.put(os.path.join(REPO, "tools/winshots.sh"), R + "/winshots.sh")
        # the é file, byte-exact: same content winshots.sh writes with \303\251
        t.rm(R + "/test/args/caf\xe9.sql")
        t.write(R + "/test/args/caf\xe9.sql", CAFE_SQL)
    except Exception as ex:
        fail("upload failed: %s" % ex, 3)

    # ---- (b) replay the battery -------------------------------------------
    transport_args = (args.transport, args.host, args.user, args.password)
    if jobs == 1:
        results = run_serial(t, specs, R, RWIN, t0)
        remote_dirs = [R + "/out"]
    else:
        results, job_dirs = run_parallel(t, specs, jobs, R, RWIN, t0,
                                         transport_args)
        remote_dirs = [job_dirs[i] for i in sorted(job_dirs)]

    all_shots = []
    for r in results:
        all_shots += r["shots"]

    # every result, whatever the outcome - then the exit-code semantics
    bad = [r for r in results if r["status"] != "ok"]
    for r in bad:
        tail = "\n".join([l for l in r["tail"].splitlines()
                          if not l.startswith("{")][-6:])
        log("  %-16s %s\n%s" % (r["name"], r["status"], tail))
    log("runs: %d/%d ok" % (len(results) - len(bad), len(results)))
    if any(r["status"].startswith("skipped") for r in results):
        fail("total battery timeout (%ds) - the rest were not started" % TOTAL_TIMEOUT, 2)
    if any(r["status"] == "timeout" for r in results):
        fail("a script timed out (killed remotely) - see the results above", 2)
    if any(r["status"].startswith("setup:") for r in results):
        fail("setup/transfer failures - see the results above", 3)
    if bad:
        fail("harness failures - see the results above", 1)

    if "session.script" in selection:
        # the grid-clip scissor check belongs to session.script; a scoped run
        # without it simply cannot prove it
        if not any("06f-gridclip-x" in l for l in all_shots):
            fail("grid-clip check: shot 06f-gridclip-x missing from the run")
        log("grid-clip: expectgridclip passed and 06f-gridclip-x captured "
            "(real D3D11 scissor)")

    # ---- (c) fetch shots + logs -------------------------------------------
    shots_dir = os.path.join(out_local, "shots")
    fetch_shots(t, remote_dirs, shots_dir)

    # ---- (d) record / verify ----------------------------------------------
    hash_local = os.path.join(out_local, "shots.hash")
    with open(hash_local, "w") as f:
        f.write("\n".join(all_shots) + "\n")

    if mode == "record":
        with open(baseline_local, "w") as f:
            f.write("\n".join(all_shots) + "\n")
        log("baseline RECORDED: %s (%d shots) - left uncommitted for the user to review"
            % (args.baseline, len(all_shots)))
    else:
        with open(baseline_local) as f:
            base = [l.rstrip("\r\n") for l in f if l.strip()]
        cur = [l.rstrip("\r\n") for l in all_shots if l.strip()]
        if not full_battery:
            # a scoped run verifies against the baseline's entries for exactly
            # the shot names it collected, in baseline order
            have = set(l.split()[1] for l in cur if len(l.split()) > 1)
            base = [l for l in base if len(l.split()) > 1 and l.split()[1] in have]
        if base == cur:
            log("verify: %d screenshots identical to %s" % (len(cur), args.baseline))
        else:
            diff = os.path.join(out_local, "shots.diff")
            import difflib
            with open(diff, "w") as f:
                f.writelines(difflib.unified_diff(base, cur,
                                                  "baseline", "run", n=1))
            fail("%d screenshots differ from %s - see %s" % (
                sum(1 for a, b in zip(base + [""] * len(cur),
                                      cur + [""] * len(base)) if a != b),
                args.baseline, os.path.relpath(diff, REPO)))

    dt = time.time() - t0
    log("done in %.0fs: %d shots, mode=%s, jobs=%d" % (dt, len(all_shots), mode, jobs))
    t.close()
    sys.exit(0)

if __name__ == "__main__":
    main()
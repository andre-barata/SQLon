# SQLon

A native SQL editor for Windows, Linux and macOS, in C, with the look and feel of
Microsoft SQL Server Management Studio: object explorer, tabbed query windows
with syntax colouring, a results grid, a messages panel, and a status bar. It is
compatible with Microsoft SQL Server and all of its versions (near 100%
compatible), and carries SQLite built in.

* windowing: [RGFW](third_party/RGFW.h) (single header)
* rendering: a batched quad/SDF renderer
  ([libs/engine/ng_gpu.h](libs/engine/ng_gpu.h)) with a compile-time backend
  seam - **Direct3D 11 on Windows** (WARP, built into d3d11.dll, is the
  software path on driverless machines), **OpenGL 3.3 core on Linux**, the
  Cocoa/NSOpenGL path on macOS, and OpenGL in the headless harness, through a
  small runtime-loaded GL entry-point table
  ([libs/engine/ng_gl.h](libs/engine/ng_gl.h)) - no SDL, no GTK, no toolkit
* text: stb_truetype glyph atlas with 3x horizontal oversampling and sub-pixel
  coverage compositing ([libs/engine/ng_text.h](libs/engine/ng_text.h))
* data: SQLite by default ([libs/data/dat_db.h](libs/data/dat_db.h)); Microsoft SQL Server
  - compatible with all of its versions - through the TDS backend, compiled in
  with `SQLO_TDS=1` - see [Connecting](#connecting-a-file-or-a-server)
* every resource (the two font faces, the two icon sheets) is embedded in the
  executable, subset and deflated with a checksum, so there are no runtime file
  dependencies and no third-party decompression library
  ([libs/engine/ng_res.h](libs/engine/ng_res.h), [libs/engine/ng_inflate.h](libs/engine/ng_inflate.h))

## Project layout

The program is four things: three static libraries and the application that
links them. The dependency only ever points up - the app sees all three
libraries, the UI and data libraries see the engine, and nothing in `libs/`
includes anything in `src/`.

```
libs/engine/   libengine.a   GL loader, GPU, text, resources, inflate
libs/ui/       libui.a       viewmodel layout tree, text-field model + skin,
                             button/row skin, scroll clamp helpers
libs/data/     libdata.a     keywords, SQL front end, sqldb, connections, platform fs
src/           the app       ui*, editor, host, the two mains
```

All three libraries are built from single-header modules with an implementation
gate: declarations are always visible, definitions compile only in a
translation unit that defines `NG_<MODULE>_IMPL` first. The engine is one
such TU (`libs/engine/engine.c`, all five gates); the UI toolkit is one TU
(`libs/ui/ui.c`, its five gates); the data layer is one TU too
(`libs/data/data.c`, all five gates). **Exactly one TU per binary may define a
gate** - the app's mains define only `SQLO_HOST_IMPL`, and the tests that need
engine code compile their own gated copies instead of linking `libengine.a`.
Each library directory carries a README with the per-module API and the
build/link rules: [libs/engine/README.md](libs/engine/README.md),
[libs/ui/README.md](libs/ui/README.md),
[libs/data/README.md](libs/data/README.md).

| file | role |
|---|---|
| `libs/engine/ng_config.h` | every tunable: metrics, theme colours, animation timings |
| `libs/engine/ng_common.h` | strings, text document with undo, UTF-8 (incl. stepping back from a caret), word rule, easing curves, hashing |
| `libs/engine/ng_gl.h` | GL function-pointer table, loaded at runtime (no link-time GL dep) |
| `libs/engine/ng_shaders.h` | GLSL sources: batched quads + SDF rounded rects (OpenGL backend) |
| `libs/engine/ng_shaders_dx11.h` | the same scenes as HLSL (D3D11 backend); precompiled to DXBC by `tools/gen_dxbc.py` into `ng_shaders_dxbc.h` |
| `libs/engine/ng_shaders_dxbc.h` | generated: the six D3D11 shaders as DXBC blobs embedded in the executable, tied to the HLSL by its sha256 |
| `libs/engine/ng_gpu.h` | batching renderer (backend-independent core), scissor clipping, offscreen FBO, read-back; picks the backend at compile time |
| `libs/engine/ng_gpu_be_gl.h` | the OpenGL backend of the `ng_gpu_be_*` seam (Linux, headless, and the Windows `SQLO_GPU_GL=1` escape hatch) |
| `libs/engine/ng_gpu_be_dx11.h` | the Direct3D 11 backend of the seam (the Windows default; WARP retried when no hardware adapter answers) |
| `libs/engine/ng_text.h` | font atlas, sub-pixel text runs, hit testing |
| `libs/engine/ng_res.h`, `libs/engine/ng_res_data.h` | resource accessors; generated, subset + deflated, CRC-checked |
| `libs/engine/ng_inflate.h` | RFC 1951 decoder for the embedded resources (no zlib dependency) |
| `libs/engine/engine.c` | the one TU that builds libengine.a (defines the five gates) |
| `libs/data/dat_keywords.h` | T-SQL and SQLite keyword/type/function tables |
| `libs/data/dat_sql.h` | dialect-aware tokenizer, colour runs, folding, batch split, intellisense context |
| `libs/data/dat_db.h` | connections, result sets, object-explorer catalog, script generation |
| `libs/data/dat_conn.h` | the saved-connections list: parse, serialize, load/save |
| `libs/data/dat_platform.h` | the small filesystem the data layer needs (extracted from host.h): paths, the UTF-8 file open, config folder, mkdir |
| `libs/data/data.c` | the one TU that builds libdata.a (defines the five gates) |
| `libs/ui/ui_viewmodel.h` | layout tree shared by the desktop app and the tests |
| `libs/ui/ui_field.h` | a box of text: value, caret, selection, word motion, deletion - no drawing, no key codes |
| `libs/ui/ui_fieldui.h` | the shared one-line text-box skin: view, paint, hit, keys - parameterised on hooks, no app state |
| `libs/ui/ui_skin.h` | the button / menu-row painters the dialogs, find bar and popups share |
| `libs/ui/ui_scroll.h` | the wheel and keep-visible scroll clamps the panes share |
| `libs/ui/ui_scrollbar.h` | the scroll bar widget: track-and-thumb geometry, paint, press hit and drag-to-offset - the one every pane that owns a scroll offset uses |
| `libs/ui/ui_strip.h` | the scrollable row: a row wider than its window (the tab strips) with one owner for the scroll offset, the end arrows and their presses |
| `libs/ui/ui_combobox.h` | the reusable combobox: a box with a dropdown arrow, a single-select list of text rows below it, the pick reported through a callback |
| `libs/ui/ui_seg.h` | the segment control: one control, not a row of buttons - the active segment wears a pill that slides between segments on a shared ramp |
| `libs/ui/ui_winzone.h` | the grab bands a borderless window lets the pointer take so it resizes from its edges and corners - pure geometry |
| `libs/ui/ui_keycodes.h` | the key vocabulary the hosts map window-system key events onto: the codes, the modifier mask, the two macros that name a key by its character |
| `libs/ui/ui.c` | the one TU that builds libui.a (defines the five gates) |
| `src/editor.h` | the editing surface: caret, selection, indentation, folding, find |
| `src/ui.h` | the application's state and the sections below, included in order |
| `src/ui_misc.h` | the sections too small to be files of their own - dialog, state, helpers, explorer tree, messages, tabs, splitters, the editor node, carry, find, menus, context menus, completion, frame, lifecycle - in one TU |
| `src/ui_backup.h` | hot exit: every dirty tab's text and its title/path/connection sidecar copied to disk the moment it goes dirty, read back on the next start |
| `src/ui_grid.h` | the results grid and its scroll bars: cell form, measurement, sort, paging, column resize |
| `src/ui_modal.h` | the modal dialog's frame: placement, open/close, visibility, and the field carets |
| `src/ui_conn.h` | saved connections and the list of them, the live connection slots, and the dialog's painting and press/click/key handlers |
| `src/ui_action.h` | the commands: tabs, execute, files, scripting, the dispatch |
| `src/ui_layout.h` | the layout tree, built once: the panel nodes, the titlebar icon, the menu and find-bar placement |
| `src/ui_input.h` | pointer and keyboard, routed to the node that owns them |
| `src/ui_window.h` | the remembered window: last position, size and the two splitter positions, kept in window.ini - included by main_desktop.c, not by ui.h |
| `src/host.h` | shared window/GL initialisation for the desktop and headless hosts |
| `src/main_desktop.c` | RGFW window, fixed timestep loop |
| `src/main_headless.c` | scripted UI session under Xvfb, writes PNG screenshots |
| `third_party/` | the vendored dependencies: RGFW.h, the single-header windowing layer; the sqlite3 amalgamation; the stb headers (image load and write, rect pack, truetype) |
| `gen/` | intermediate generated font subsets - the `res/*.ttf` faces cut by `tools/mksubset.py`, feeding `libs/engine/ng_res_data.h`; shared and out of the build tree |
| `res/resources.rc`, `res/` | Windows icon, version info and DPI manifest |
| `tools/` | icon sheet + .ico generators, font subsetter, resource embedder, the PE reader, the region finder, the contrast grader, the PNG cropper, the shader twin linter (`check_shaders.py`) and DXBC blob regenerator (`gen_dxbc.py`, local route `gen_dxbc_local.py`), the dead-code check (`deadcode.py`), the FreeTDS/OpenSSL cross-build (`winbackend.sh`), and the Windows screenshot-baseline runners (`winshots.sh`, and the VM battery `winsmoke.py`) |
| `test/` | unit tests (`test_*.c`), the scripted sessions, recorded glyph digests |

## Completion: reading the catalog, not guessing at it

The popup keeps the one decision every SQL editor gets wrong: **Tab accepts,
Enter does not.** Enter in a SQL editor means "I have typed a sentence", and a
popup that eats it makes a half-written word impossible to finish. Tab is
unambiguous. Up/Down/PageUp/PageDown move, Esc dismisses, `Ctrl+Space`
(`Lab > Autocomplete` toggles the automatic policy) opens it over a bare caret.

Two properties of the C version shape the design:

* **The explorer is lazy; completion cannot be.** `SELECT Bu` needs the columns
  of the tables to know that `Bu` is `BusinessEntityID` - there is no other way
  to find that out. So the first popup opens the catalog levels it needs in the
  model, bounded by `UI_INTELLI_TABLES` per keystroke so a hostile catalog
  cannot stall a keypress. The levels stay loaded, which is what the explorer
  wanted anyway: opening that node later costs nothing.
* **The candidate list points into the catalog tree.** `ui_tree_free()`
  closes the popup along with the tree: a disconnect must not leave the next
  frame drawing freed names.

Inside the list, rank beats alphabet: the objects the statement already names,
then their columns, then every other column, then functions and types, then
keywords - alphabetically within a group. `SELECT I FROM People AS p` puts
`People.ID` above `Orders.ID` and `Ships.ID` even though `O` and `S` sort first,
because on a catalog with a hundred tables the alphabet buries the one column
belonging to the table you are writing about.

Qualifiers resolve through aliases, and the alias may be written *after* the
caret: in `SELECT ... FROM Person AS p WHERE p.` the `p.` is to the left of the
`FROM`, and it still offers Person's columns, because
`dat_sql_query_context()` collects aliases from the whole containing statement
instead of only the text behind the caret. Quoting is stripped on the way
(`[dbo].[Person]` matches `Person`), and a qualified list offers columns only -
you cannot call a column.

Escape and Tab record the word they dismissed, and auto-open stays quiet until
the word changes: committing `BusinessEntityID` with Tab must not pop a list
back over the word it just typed. The same rule covers caret movement - a popup
follows typing, not the cursor. Left, right, Home, End, a click, or choosing a
row leaves it alone; only a keystroke that changes the word in front of the
caret asks for one, so the list never reappears over the word being edited.

Hovering a row *is* selecting it (`ui_intelli_draw` takes `sel` from the
pointer), which is why the session script parks the mouse away from the popup
before sending `Down Down` - a pointer resting over the list would keep snapping
the selection back to the row under it.

## Connecting: a file or a server

The connect dialog is the whole product surface for "where does this query run":
the server type control, the authentication switch, the prefill of the last
attempt, and the refusal that leaves the dialog open with what it got back. The
C session asserts that surface. What ships:

```
Connect to Database
  Connection type   [ SQL Server | SQLite file ]
      SQL Server     Server address [...................]
                     Port (blank = default) [...........]
                     Authentication [ SQL Server auth | Windows auth ]
                     Encryption     [ off | request | require ]
                     (SQL) User name [............]  Password [.........]
                     Database [......................]
                     A server address is required.       <- red, in the panel
      SQLite         Database file [....................] [ Browse ]
                                                      [ Connect ] [ Cancel ]
```

What each choice is doing:

* **Server type first.** SQLite asks for a file and nothing else; SQL Server asks
  for an address, credentials, encryption and a database. Fields the chosen
  combination cannot use are not shown dimmed, they are not shown.
* **Encryption is a control of three named levels** (off / request / require),
  not a pair of checkboxes: Microsoft's drivers encrypt by default *and validate
  the certificate* from driver 18 onwards, so a lab server with a self-signed
  certificate dies in the handshake unless the level says otherwise.
* **Database is editable and listable.** Empty means the server default, which is
  `master`, and the dialog writes that back into the field so the form shows what
  was actually connected to.
* **A failed connection keeps the dialog and the text**, and says which field is
  wrong. `Connect` is never a dim button.
* The connection is displayed in **one** place: the right end of the status bar
  (`Connected: lab01 · SQLon demo`, or the file for SQLite). The query toolbar
  does not repeat it. Choosing among connections belongs to the Object Explorer,
  which lists every connection, open ones as trees and shut ones greyed with a
  plug to click.

The dialog is deliberately the driver's own shape. Each field is one keyword, which
is why the fields are these and not SSMS's eleven-tab options page:

| field | SQLite | connection-string keyword |
|---|---|---|
| server type | `sqlite3_open(file)` | driver choice |
| file | the file | - |
| server address | - | `SERVER=` (`host\instance` -> instance lookup) |
| port | - | `SERVER=tcp:host,PORT` / `DBSETLPORT` |
| SQL authentication | - | `UID=` + `PWD=` |
| Windows authentication | - | `Trusted_Connection=yes` (SSPI on Windows, Kerberos/GSSAPI on Linux) |
| encrypted | - | `ENCRYPT=yes|no` |
| database | - | `DATABASE=` |

The panel carries no list of saved connections: the Object Explorer already lists
every connection, open ones as trees and shut ones greyed with a plug to click,
which is where choosing among them belongs (see Object Explorer), and the form's
own rows give the room back in a short window.

Decisions the form's shape carries:

* **The form is measured in rows and the panel width is fixed (470 px).** A panel
  sized to its own title gives a server address a box 60 px wide. The width has to
  fit the longest field, not the longest sentence.
* **The panel is placed every frame**, like every other dialog. Switching to SQL
  Server adds rows, which changes the panel height, which moves every box in it -
  and the hit test reads the same numbers the drawing does.
* **Tab walks the form, not the buttons.** The ring is the boxes this type of form
  has, then the Browse button where there is one. Enter and Esc reach Connect and
  Cancel anyway. What the ring does include is the button: a control the pointer can
  press and the keyboard cannot reach is half a control, so `brSel` says when the
  ring is on it, and typing is the box answering for itself, which takes the ring
  back.
* **A new connection opens the form on SQL Server.** Not on the type of the tab
  behind the dialog: the in-memory SQLite database the program starts on is a
  fallback nobody chose, so copying it would open the form on the file half for
  most people who open it. A file connection is reached by naming it in the
  explorer, where the file is already listed.
* **A window shorter than the form takes the space out between the rows**, down to
  4 px, and never a row itself. Measured at the usual 12 px, the eight-box SQL
  Server form is 547 px tall and its Connect button sits below the bottom edge of a
  560 px window; compressed it is 491 px and every box and both buttons are on
  screen. Dropping a box to fit would make a form that cannot be answered.
* **The caret in a field blinks on the same clock as every other caret** - a dialog
  that cannot say `the keyboard is in this box` cannot say what a caret is for.
  See the section on the caret at the end of this file.
* **The field's own view scrolls to keep the caret in sight**, and the caret is
  measured from the whole prefix rather than a sum of per-glyph advances, so the
  highlight band and the caret cannot drift apart on a face that kerns.
* **The password box draws one square per codepoint**, scrolled from the right.
  Squares say "hidden" without leaking the shape of what was typed; one per byte
  would turn an accent into three.
* **Ctrl+A, typing over a selection, Shift+arrows, Ctrl+C and Ctrl+V work in a
  field.** A box you cannot empty in one keystroke is a box you empty by holding
  Backspace down.
* **An error belongs to the attempt, not to the form.** It is cleared by a
  keystroke that can change the text, by a click on any box or control, and at
  the start of every Connect. A red sentence that survives the fix to the box it
  refers to sends the reader back to a problem that is gone.
* **Validation names the field and puts the caret in it** ("A server address is
  required.") rather than dimming the Connect button, and a driver's own failure
  text goes in the same place with the typed text still above it.
* **SQL Server is the left cell, SQLite the right one.** The control answers "which
  server am I talking to", and the order is the order on screen. The program still
  *starts* on the memory SQLite example - nothing was chosen to make that the
  connection - and the dialog opens on SQL Server for exactly that reason: a
  connection nobody chose does not get to decide which half of the form is offered.
  Sitting on a real SQLite file does decide, because opening the other half would hide
  the box for the database you are in.
* **The port is a box, not a suffix.** `host,1433` is the Sybase and ODBC spelling and
  the DB-Library path answers it with "Server name not found in configuration files"
  and "Unknown host machine name" - measured against three servers, which is also why
  the saved-connection fixture contains none. `DBSETLPORT` is honoured: 1433
  reaches a server, 1444 on the same host is refused. A setting that reached nowhere
  would make the box decoration, and a port with nothing on it is refused at our layer
  in `test/sqlserver` suite F for the same reason.
* **Encryption is three named cells, not a checkbox.** A checkbox answers "on or off"
  to a question with three honest answers, and the cells carry the library's own words
  (`off`, `request`, `require`) so there is no third vocabulary for the label and the
  wire to drift apart. `strict` is not offered: it asks for TDS 8.0, which Microsoft
  never implemented, and both servers tried answer "Cipher is (NONE)" under it.
* **What is reported is what was negotiated, not what was asked.** After connecting, the
  server is asked (`sys.dm_exec_connections`) whether *this session* is encrypted, and
  the Messages panel says so. The two answers differ: `request` encrypts the login
  packet and nothing after it, so a 2025 server shows 216 lines of TLS handshake in the
  protocol dump and still reports the session as unencrypted - both true at once, and
  "encrypted" true of only half of it. A 2000 server has no such view, so the sentence
  says the server does not report, rather than guessing from the request.
* **A saved record with no `encrypt=` line means `request`, not `off`.** Reading the
  absence of a key that did not exist yet as the lowest level would quietly downgrade
  every connection saved before it - the one mistake a format change like this can make
  by itself. The port is part of a connection's identity (one host on two ports is two
  servers); the encryption level is not, since it says how the trip is made and not
  where it goes.

One thing the session enforces by omission: the connect shots never attempt a real
SQL Server connection. A driver's error string is not the same string in a
FreeTDS build and in a SQLite-only build, and the pixels of the session have to be
identical between the two. What is tested is the dialog's own refusal, which both
builds can give.

### The Windows binary, with a server backend, as one file

`make windows-tds` produces an `.exe` that talks to SQL Server and asks nothing of the
user but the file. It is an ordinary cross-compile against two static Windows libraries
that `make winbackend` builds with mingw-w64 (FreeTDS 1.6, OpenSSL 3.0.18, versions
pinned in `tools/winbackend.sh` because an unpinned "latest" turns a working build into
a bisect). The byte measurements for every flag below live in that script's header; what
this section keeps is the contract each measurement accepted:

* **The import table is operating-system DLLs and nothing else**: `kernel32`, `user32`,
  `gdi32`, `advapi32`, `shell32`, `comdlg32`, `msvcrt`, `ws2_32`, plus `d3d11` and `dxgi`
  (d3dcompiler_47.dll is `LoadLibrary`'d lazily, only if an embedded shader blob is
  refused, so it never appears here). No `libsybdb`, no `libssl`, no `libwinpthread-1`.
  `tools/checkwin.py` holds that allow-list and fails the build when it is violated - a
  guard that has never failed is decoration, so it was verified by mutation. `-static` is
  on the link line for the same reason: mingw carries winpthread as both an archive and
  an import library, and the same source is OS-only with `-static` and DLL-dependent
  without it. `make SQLO_DBG=1 windows-tds` links the same objects with symbols kept,
  because a stripped binary answers 0 to every symbol question asked of it.
* **`libsybdb.a` is one convenience archive, not a chain**: it already contains the TDS
  protocol core (60 members), so the link names three `.a` files - driver, TLS, crypto.
  Hand-listing libraries is where "statically linked" usually goes wrong, and there is
  nothing to hand-list.
* **`-fdata-sections` is off for PE/COFF, `-ffunction-sections` stays.** On PE/COFF a
  large zero-initialised static goes into file-resident `.data$NAME` instead of `.bss`,
  so dropping the first flag shrank the download with no change to the program; the
  second is what `--gc-sections` needs.
* **OpenSSL is configured down to the families this client can reach** - 24 off by
  default in `tools/winbackend.sh` (ARIA, BF, CAMELLIA, DES, RC2/4/5, SM2/3/4, WHIRLPOOL,
  RIPEMD-160 and the TLS features SQL Server never asks for); RSA, DHE, ECDHE, AES-CBC,
  AES-GCM, SHA, X.509 and TLS 1.0-1.3 stay. The guard is the live tier and not the byte
  count, because 2012 negotiates **plain DHE** and behaves identically trimmed and
  untrimmed. `OSSL_EXTRA=""` builds the full library again.
* **LTO is on both sides, via the `bkcflags` stamp** `winbackend` writes, because linking
  an LTO archive without `-flto` fails with a linker-plugin message that reads like a
  broken toolchain. `BKCFLAGS=""` builds the old way. Per-function sections in the
  cross-built libraries bought nothing and are not used.
* **Unwinding was priced and kept.** Turning off PE unwind tables shrinks the `.exe` by
  less than the `.text` growth it causes; 39 KB is not worth losing the stack unwind
  through the TLS and driver frames, which is where a crash would actually be. `NOUWIND`
  in `tools/winbackend.sh` is the knob, empty by default.
* **TLS is compiled in, and proven from a Windows binary.** `HAVE_OPENSSL 1` is a hard
  requirement of `winbackend`, which stops if FreeTDS did not take OpenSSL: the
  alternative is a driver that answers all three encryption levels identically. The proof
  is the live-server tier under wine against 2025 - `off` connects unencrypted, `require`
  connects and the server says **encrypted** - and port 1433 connects while 1444 is
  refused, so the dialog's Port box reaches the Windows wire. OpenSSL keeps its x86
  assembler (`nasm`).
* **SSPI is compiled in** (`HAVE_SSPI 1`), which is what Windows authentication needs. It
  is **not tested** - no domain, no KDC - and the gap is stated: the encryption levels
  are measured, integrated authentication is not.
* **A wine GUI run would prove nothing about the backend**: wine's `opengl32` lacks what
  the GL build needs. Every Windows claim above comes from a binary that needs no GL,
  driven against real servers.

### The TLS floor on old servers, and the freetds.conf the program writes

SQL Server 2012 without the TLS 1.2 update offers only TLS 1.0 and 1.1, and two
independent floors refuse those: FreeTDS' OpenSSL layer sets
`SSL_OP_NO_TLSv1 | SSL_OP_NO_TLSv1_1` unless `freetds.conf` says otherwise, and
OpenSSL 3.x refuses them again at its default security level. The Linux build
never sees this - its FreeTDS uses GnuTLS, which sets no such floor - but the
Windows binary links FreeTDS with OpenSSL, and there the 2012 instance drops the
socket mid-handshake (dblib reports 20017 *"Unexpected EOF from the server"*)
unless the configuration file opens the floor.

`dblib` has no login option for any of it: `dbsetlname`/`DBSETENCRYPTION` asks
*whether* to encrypt and that is all, so the only lever is a configuration file.
The program writes one into its own configuration folder and points `FREETDSCONF`
at it (`dat_tds_conf` in `libs/data/dat_db.h` for the words,
`sqlo_tds_conf_prepare` in `src/host.h` for the file), and **leaves it alone
entirely if `FREETDSCONF` is already set** - someone who maintains that file by
hand knows their network better than this does. The file's job is narrow, and
the two builds differ: on the OpenSSL build the lines move 2012 from
`opened=0` to `opened=1`; the GnuTLS build ignores the TLS-version lines.

What the wire actually carries, read off the dump when the servers were up:
2025 negotiated TLS 1.2 / `ECDHE_RSA_AES_256_GCM_SHA384` and 2012 negotiated
TLS 1.2 / `DHE_RSA_AES_256_GCM_SHA384`, with **no TLS 1.3 offered at all** -
1.3 needs TDS 8.0 / Force Strict Encryption, which DB-Library does not speak.
2012's suite is plain DHE, which the shipped cipher string does not admit, so
the string is not the whole story of what gets offered; the checkable claims are
the dump's `Selected cipher suite` line and the server's own
`sys.dm_exec_connections.encrypt_option`, which is what the tier reads.

The live tier writes that file itself (`SQLO_TEST_CONF` in
test/sqlserver/run.sh`), so the suite speaks to the server that needs the line,
not only to the ones that do not. And the app's own startup path is checked by
evidence, not by reading the code: run it once and `freetds.conf` appears in the
configuration folder; back-date the file and run again, and the timestamp is
untouched.

The "write only when it differs" contract is written against
`dat_file_read`'s answer, which is **0 on success**: identical words must still
return 0, different words must return -1 when the write is refused. A check
written `if (!dat_file_read(...))` reads as English and does the opposite -
every successful read triggers a rewrite.

### Which SQL Server driver

The backend that runs today, on every platform, is the FreeTDS **DB-Library**
backend: `SQLO_TDS=1` on Linux and macOS, and on Windows a cross-compiled
static FreeTDS linked into the one `.exe` (`make windows-tds`, below). SQLon is
compatible with Microsoft SQL Server and all of its versions - the live tier
drives 2000, 2012 and 2025, which is the range the code has to survive.

ODBC is the path the design points at for the future, for reasons about what
comes later rather than about what the current backend fails at - integrated
authentication on Linux, certificate-validating TLS, and an API Microsoft still
documents:

* **Windows**: `odbc32` ships with the OS; the Microsoft ODBC Driver 17/18 for SQL
  Server is the driver users install (or the installer bundles). Integrated auth is
  `Trusted_Connection=yes` through SSPI, which is what "Windows authentication"
  means to every SSMS user.
* **Linux**: `unixODBC` as the driver manager plus `msodbcsql17`/`msodbcsql18` from
  the Microsoft repository; **FreeTDS' own ODBC driver as the fallback** when the
  MS driver is not installed, since it is in every distro. Same code, one less
  protocol quirk to carry.
* One backend, one error channel: ODBC's `SQLGetDiagRec` gives the same message the
  server sent, which is what the Messages panel wants.

Open, and the dialog will have to answer them: whether Azure AD / Active Directory
interactive authentication gets a third entry in the authentication combobox (the
driver supports it; it opens a browser for a token), and whether "remember this
connection" stays on by default.

Saved connections live in one plain-text file (`~/.config/sqlon/connections.ini`,
`%APPDATA%\SQLon\` on Windows), capped at 15 most-recent entries, holding every
field above except the password - `server=`, optional `port=` and `encrypt=`, `auth=`,
`user=`, `database=`, and no key that could carry a secret. The file is written so a
person can read it and delete one entry by hand; the header says in words that no
password goes in it, because a file that does not explain itself invites someone to add
the missing line.

## Building

**One directory per target triple, fixed names — never invent another.**
Every binary lands in `build/<os>-<arch>/` for its target triple —
`linux-x64`, `linux-arm64`, `win-x64`, `win-arm64`, `macos-x64`, `macos-arm64`.
The triple is auto-detected from the host (`uname`); `TRIPLE=` overrides it for
cross builds, and a triple whose toolchain the host lacks fails with a message
instead of building silently against the wrong one. Inside a triple directory
the kinds are `sqlon` (the desktop app) and `headless` (the scripted driver),
both static as they are linked today; variants are suffixed artifacts of the
same name — `headless-tds`/`sqlon-tds` under `SQLO_TDS=1` (which
`SQLO_STATIC_TDS=<prefix>` implies), the `asan_*` suites and the rows-100
`test_rows` carry the markers they always did. The Windows deliverable lives
in `build/win-x64/` whatever the host is (`WINBUILD`). Objects are only
interchangeable within one configuration and compiler/LTO stamp, and a shared
name across two configurations would be a stale-binary trap, so the suffixes
are not optional; a second name for the same configuration is a trap too.
Never pass `BUILD=` to aim a build somewhere new, and never copy an exe into a
numbered or dated folder — the Windows deliverable has exactly one path, see
`.pi/skills/winbuild`. `make clean` removes `build/` and `gen/`. The shader pipeline
(the GLSL/HLSL pairs and the DXBC blobs `tools/gen_dxbc.py` generates) is
documented in the **builds** skill's Shader pipeline section — run
`tools/gen_dxbc.py` before building or verifying whenever `ng_shaders_dx11.h`
changed.

```
make test        # unit tests (incl. glyph digest regression and the dead-code check)
make asan        # the same tests under ASan + UBSan + leak check
make headless    # the scripted UI driver binary (build/linux-x64/headless)
make sqlon       # the desktop GUI binary (build/linux-x64/sqlon) - the same
                 # main_desktop.c the Windows exe links, on X11 + EGL here
make sqlon-mac   # the desktop GUI binary on macOS (build/macos-<arch>/sqlon) - the
                 # same main_desktop.c on RGFW's Cocoa/NSOpenGL path; CI builds it
                 # on the macOS arm64 runner. SQLO_STATIC_TDS=<prefix> links the
                 # static backend tools/osxbackend.sh builds (lands as sqlon-tds)
make headless-mac # the same scripted UI driver on the Cocoa path, for CI
make shots       # run the scripted UI session: PNGs and hashes
make session     # the same session compared with the tracked baseline test/shots.sha
make session-update # look at the triple directory's shots first, then move that baseline
make session-asan  # the same session under ASan/UBSan: same pixels, no report
make tds-headless # the same driver with the SQL Server backend in it (headless-tds)
make sqltest     # SQL Server over TCP, against real instances (needs
                 # SQLO_SQL_SERVERS=host:password ...; skips when not set)
make linuxbackend # build the native STATIC FreeTDS + OpenSSL backend (one-time,
                  # tools/linuxbackend.sh) that SQLO_STATIC_TDS links into
                  # sqlon/headless - the Linux counterpart of winbackend
make macbackend  # the same one-time backend build for macOS
                  # (tools/osxbackend.sh)
make checkldd     # gate: the static-TDS sqlon/headless must carry no
                  # libsybdb/libssl/libcrypto in ldd (SQLO_STATIC_TDS=1 form)
make checkldd-mac # the same gate on macOS, asked with otool -L
make winbackend  # cross-compile FreeTDS and OpenSSL as STATIC Windows libraries (one-time)
make windows-tds # THE Windows .exe (build/win-x64/sqlon.exe): SQL Server backend
                 # linked in, statically - one file, no DLLs to ship
make checkwin    # read the static TDS .exe back (icon, manifest, version info, imports) and run
                 # the host layer's, the language layer's and the save-to-file tests as
                 # Windows binaries under wine
make checkwin-self # corrupt a copy and require the matching check to fail
make build/win-x64/headless.exe # the D3D11 session harness (no window) that
                            # tools/winsmoke.py uploads to the Windows VM - the
                            # real-D3D11 pixel gate (.pi/skills/winvmsmoke)
make resources   # regenerate libs/engine/ng_res_data.h and res/sqlon.ico
make atlas       # print the current glyph digests (test/atlas.sha; checked by make test)
make clean
```

### What the Windows .exe renders with

The Windows build renders with **Direct3D 11** by default. `d3d11.dll` and
`dxgi.dll` ship with every Windows since Vista, Server Core included, so there
is nothing to install and nothing to bundle. On a machine with no GPU driver -
a VM, a Server Core install - D3D11 falls back to **WARP**, the software
rasterizer built into d3d11.dll; that replaces the bundled-Mesa
software-GL path, which has been removed. The shaders are HLSL
(`ng_shaders_dx11.h`), precompiled to DXBC and **embedded in the executable**
(`ng_shaders_dxbc.h`, generated by `tools/gen_dxbc.py` on a Windows box -
re-run it whenever the HLSL changes; the generated header carries the
shader source's sha256 so staleness is visible). **d3dcompiler_47.dll is not
required at runtime**: the DLL is only `LoadLibrary`'d (46 or 43
accepted, tried in order) if this machine's driver refuses an embedded blob,
and the runtime compile of the same HLSL is that fallback - same compiler,
same bytecode, identical pixels either way; `sqlodbg.log` names the path each
stage took. Every D3D11 diagnostic goes to stderr **and** to
`sqlodbg.log` beside the executable.

The escape hatch is `make SQLO_GPU_GL=1 windows-tds`: the same source with the
OpenGL backend compiled in instead, which needs a system GL 3.3 driver - there
is no software fallback on that path anymore. Linux and the headless build are
unchanged: OpenGL 3.3 core over EGL.

Add `SQLO_TDS=1` to any target to compile the SQL Server backend in (needs the
FreeTDS development package; the code is inert without the define). It lands as
suffixed artifacts beside the plain ones in the same triple directory
(`headless-tds`, `sqlon-tds`), so a backend run never disturbs the working
tree's objects. `SQLO_LTO=1` works differently: it reuses the same build
directory - the stamp file every object depends on names the LTO flag, so
flipping it invalidates the whole object set rather than forking a second one.

There is one toolchain: gcc with bfd. `SQLO_LTO=1` on our own code alone is worth
10,232 B of 1,115,360 on Linux and 4,547 B of 2,468,057 on Windows (see Binary size),
which is not worth a slower link and a full rebuild on every flip while the program is
still moving; `make SQLO_LTO=1` takes it explicitly.
The Windows backend build is the exception and has `-flto` on by default, because there
the libraries are compiled with it too and the same flag is worth 354,304 B rather than
4,547 - an archive built without `-flto` is ordinary machine code and the linker's LTO
pass cannot see into it (see Binary size). Objects remember the compiler version and the
LTO level they were built with - the stamp file every object depends on names both -
so a toolchain upgrade does not need `make clean`, but it does mean recompiling
everything under the new flags.

`python3` is needed to regenerate the embedded resources (fontTools for the
subsetting step: `apt install python3-fonttools`); `xvfb-run` and Mesa/llvmpipe
are needed for the headless test targets.

### Windows resources

`make windows-tds` compiles `res/resources.rc` into `build/win-x64/appres.o` and links it in:
the application icon (`res/sqlon.ico`, generated by `tools/mkico.py` at 7
sizes from 16 to 256 px), a version block, and a manifest asking for
per-monitor DPI awareness, which makes Windows give the window its real pixel
size instead of a stretched 96 DPI bitmap. (The host already carries a
content-scale factor through to the renderer; using it to lay out and bake fonts
at the monitor's scale is still to do.) Only the Windows binary carries a
resource section.

Two windres traps, both of which present as "syntax error on line 1": a
semicolon comment after a `BLOCK` statement, and a named resource ID that no
header defines (write `1 ICON "..."`, not `IDI_APPICON ICON "..."`). The object
also has to be produced with `-O coff`: `ld` cannot read a `.res`.

### Window placement and the mouse cursor

The desktop window is placed by us rather than by the window manager: it is
centred on the primary monitor's **work area** (what is left after panels and
docks), and if the requested size does not fit that area at all it is parked at
the corner of the area and asked to maximise instead. RGFW only exposes the
monitor list through `RGFW_getMonitorsPtr`, which asserts against a `NULL`
buffer even when asked for a count alone, so the pointers are fetched into a
zeroed array and an empty first slot means "leave it to the window manager".

The cursor is a decision made in `ui.h`, not in the host: each frame
`ui_update_cursor()` looks at the node under the pointer and sets `A.cursor`
to arrow, I-beam, resize-left/right or resize-up/down. The text area gets the
I-beam; the line-number gutter, which takes whole lines and carries the fold
markers, stays an arrow.

**A text box gets the I-beam too, and asks the same question the click asks.**
The rule above is written in terms of *nodes*, and none of the text boxes are
nodes: the find bar's pattern box and every box in a dialog are painted by a
custom node and hit-tested by the app. So the I-beam appeared over the editor
and over a text drag, and nowhere else - a pointer resting in the path box, the
file box or the pattern box showed an arrow, which is exactly what a box that
will not take text shows. `ui_field_under()` now answers "which text box is this
pointer in", and the press, the drag and the cursor all go through it
(`ui_field_hot`, `ui_find_box_hot` - the rectangle was spelled four ways before
this, in the press, in the release, in the modal's own release, and not at all
in the cursor). A handle still wins: a splitter, a column edge and a scroll
bar's thumb are not text, and an I-beam over a thumb offers to select something
that cannot be selected.

None of it is visible in a screenshot - the window system draws the cursor, not
this program - so it is pinned as state: `box.script` walks the pattern box, its
blank ends, the file box, the Browse button, the type choices, the editor, its
gutter and the splitter, and `file.script` contrasts the path box with a recent
offer beside it (an offer is chosen, not edited, so it stays an arrow). A drag in progress keeps its cursor even after the
pointer runs past the widget it started on, otherwise dragging a splitter to
the far side of the window turns the cursor into an arrow mid-drag and the
resize looks broken. `main_desktop.c` maps the value onto a system cursor and
only calls `RGFW_window_setMouseStandard` when it changes. The headless harness
dumps the same number, so the choice is testable without a window system.

A press in the editor places the caret where the button went down (`onPress`, a
hook the view model calls on the button going down, since `onClick` only fires
on release), and moving with the button held extends the selection from there -
which is also why double-click detection happens on the press: waiting for the
release means the second press inserts nothing and the caret never reaches the
word.

## Resources: subset, deflated, checksummed

`libs/engine/ng_res_data.h` is generated by `make resources` and holds four things: the
UI face, the mono face, and the icon sheet in two sizes - 16 px per cell and 32 px per
cell, for a display that says a pixel is half the size.

* **Subsetting** ([tools/mksubset.py](tools/mksubset.py), on top of python fontTools):
  the atlas bakes a fixed set of codepoints per size, and each face is cut down to the
  glyphs those codepoints actually resolve to. The TrueType hinting tables stay
  (`fpgm`, `prep`, `cvt`) - stb_truetype runs its own hinting interpreter, and dropping
  them moves pixels - while the shaper tables (`GSUB`, `GPOS`, `kern`, `post`, `VDMX`,
  `hdmx`, `LTSH`, `gasp`, `DSIG`) go: there is no shaper here, every glyph is placed by
  its own advance.
* **DEFLATE** ([tools/bin2c.py](tools/bin2c.py), raw RFC 1951 at level 9): a resource is
  deflated only when it saves more than about ten per cent. An icon sheet is already a
  PNG, so it is stored raw instead - and that is what lets `make checkwin` find the sheet
  currently in `res/` sitting verbatim inside the `.exe`. The decoder is ours
  ([libs/engine/ng_inflate.h](libs/engine/ng_inflate.h), allocation-free) because the
  alternative is linking zlib into a static Windows binary.

Every entry in the generated table carries its stored length, its plaintext length and a
**CRC-32**, so a corrupted stream fails at startup with a message instead of drawing
garbage. `ng_res_get()` inflates a resource on first use and `ng_res_release()` frees it
once the atlases are baked and the icon is on the GPU; the faces in the text engine are
nulled at that point, so anything still holding one crashes loudly rather than reading
freed memory.

Two build contracts the pipeline depends on. fontTools restamps `head.modified` with the
wall clock when it saves, so the fix is `TTFont(src, recalcTimestamp=False)` - otherwise
a tracked source file changes on every build and the binary cannot be reproduced from a
checkout. And the sub-font intermediates live in `gen/`, shared and out of the build
tree: written into `$(BUILD)` they are per-configuration, so the TDS build regenerated
the header from a different folder than `make test` had, and whichever target ran last
was the file the next build compiled.

The invariant that makes subsetting safe is [test/test_atlas.c](test/test_atlas.c). It
rasterizes every codepoint at every baked size and prints two digests per face: `FONT`
(straight from the TTF through stb_truetype) and `ATLAS` (the rectangles, offsets,
advances and line metrics `ng_text.h` handed the GPU). `make test` compares them with
[test/atlas.sha](test/atlas.sha), recorded from the unmodified upstream fonts. The
upstream files, the subsetted files and the deflated copies inside the binary all print
the same four digests - that is the proof that nothing in the pipeline moved a pixel.

## Binary size

Most of the executable is not our code, so each layer gets measured separately. Stripped
binaries:

| configuration | Linux | Windows |
|---|---|---|
| `-O2`, four faces stored raw | 2.50 MB | 2.80 MB |
| + `-Os`, section GC, no unwind tables, `strip` | 1.24 MB | 1.60 MB |
| + fonts subset and deflated - the default build today, stripped | **0.94 MB** | **1.61 MB** |
| + full LTO (`make SQLO_LTO=1`) | **0.93 MB** | **1.60 MB** |

The code has grown since each row was first measured, which is why the shipping pair is
bigger than the ladder below it - a quoted size names its commit or it means nothing.
What each step does: `-Os` takes SQLite from 1.06 MB to 0.59 MB of code for about 2%
frame cost; section GC removes the SQLite parts no query path reaches and any face no
widget loads (the 751 KB of `.rodata` became 40 KB of stored bytes once fonts were
subset and deflated); `strip -s` only on the shipped pair, the debug builds keep symbols
so a backtrace still means something. The default build is the third row and *without*
LTO: re-measured as the only variable it is worth about ten kilobytes on Linux and six on
Windows, against a link 14-17 s slower and a full rebuild every time the flag flips, and
the session's pixels were re-verified under it when it was turned on - an optimisation is
a size and speed decision and cannot silently change what the screen says.

The toolchain is not a knob: gcc + bfd builds both binaries, and a second compiler was
tried once, linked 115 KB larger for pixel-identical output, and is not wired - two
toolchains would mean two suites kept honest over a difference that is only bytes. Still
on the table, measured and refused: `-no-pie` (another 48 KB at the cost of ASLR) and
further `SQLITE_OMIT_*` flags (about 10 KB, against losing JSON, window functions or
`ANALYZE` in a user's query).

What is held as a contract is that the *flags* do not reach the screen: `-O1`, `-O2`,
`-Os`, with and without LTO, with and without the sanitizers, with and without the TDS
backend all return the same hashes, the same batcher counters and the same measured glyph
ink - the contract is stated once, under
[Screenshot sessions](#screenshot-sessions).

### Reading the .exe back

Cross compiling produces an .exe; it does not produce the .exe that was asked for. Every
way to get that wrong is silent from Linux: `windres` drops a resource whose name is not
numeric, a manifest that says `system` instead of `per-monitor-aware` renders blurry on a
scaled display and complains never, a stray link against `libgcc_dll` or `winpthread`
turns one file into "install the redistributable you forgot", and the icon can sit in the
resource tree being the wrong picture. So [tools/checkwin.py](tools/checkwin.py) parses
the PE back: the machine and optional-header format, the import table against a list of
DLLs a static binary may legitimately name, the resource counts (`7` `RT_ICON`, one
`RT_GROUP_ICON`, one manifest, one version block), the manifest's DPI and elevation
declarations, the version number compared with what `res/resources.rc` claims, and the
pictures - **both** sprite sheets located verbatim in the image, a 64-byte slice from the
middle of each proving the `.exe` carries the sheets currently in `res/` (the 16 px one
and the one a 2x display picks), plus all seven .ico entries by offset and length. 30
checks, run by `make checkwin` and `make checkwin-self`.

The manifest carries a `trustInfo` block: without a `requestedExecutionLevel` the loader
does not "inherit", it falls back to heuristics, and file and registry virtualisation
stay available - writes to a protected folder appear to succeed and are not there. A
guard that has never failed is decoration, so `make checkwin-self` corrupts a copy in
memory (`pm` to `system`, `asInvoker` removed, `msvcrt.dll` renamed, the version
restamped, twenty bytes of the embedded sprite sheet zeroed, an .ico with one size
removed) and requires the matching check to go red.

## Text rendering

Glyphs are baked once per size into a sub-pixel atlas.
Each size is oversampled 3x horizontally (`NG_ATLAS_SAMPLES`) and every
glyph is stored **six** times in its slot: three horizontal phases - the same
coverage offset by 0, 1/3 and 2/3 of a pixel - each of them stored twice, once
as ink and once inverted. The atlas is RGB8: one sub-sample per colour channel,
so a texel holds the left, middle and right third of a pixel instead of their
mean. Averaging them (or storing the atlas as R8) throws the placement away and
makes one-pixel stems - `i`, `l`, the I-beam column icon in the explorer -
vanish at some pen positions.

At draw time the pen's fractional position picks the phase
(`phase = round(frac(x) * 3)`, carrying into the integer x), and the glyph is
emitted twice into the batch: the inverted block multiplied against the
framebuffer (`GL_MODULATE`) then the normal block added in the text colour
(`GL_ADD`). That is exact coverage compositing with no alpha channel, and it is
why the same atlas serves any text colour. `NG_DUMP_ATLAS=1` writes the baked
atlas out as a PPM to look at.

Two things about that layout can be wrong while still looking like a slightly
different font: the *direction* a phase offsets the coverage, and which channel
carries the leftmost sub-sample. Both are measured rather than assumed - a
one-pixel stem is drawn while the pen moves in thirds of a pixel, and the ink is
read back off the framebuffer. On a panel whose sub-pixels run
right to left, build with `-DNG_SUBPIX_BGR=1` to swap the assignment.

## Icons: one coverage sheet, 16 px on screen

`tools/mkicons.py` rasterizes 60 glyphs into one sprite sheet. There is no image library
and no icon font: the file is written byte by byte, and every pixel is coverage, not
colour - `R = G = B = A = ink`. The GPU draws it with `NG_BLEND_PREMUL` and a per-draw
vertex colour, so *the theme colour is the icon colour*: dark theme, light theme, hover,
selection and disabled all come from one 128x128 sheet with no second upload and no
second file. The generator's geometry rules - 16x16 cell, 1 px margin (14x14 live area),
1 px strokes with **both edges on whole pixels**, square corners except discs and the
folder tab, at most three elements per glyph, coverage sampled 8x8 per output pixel,
even-odd across a shape's contours and a union across shapes - are stated in the tool's
own docstring.

**The live area has to be spent, not just declared.** A set drawn "about the size of the
cell" measures 12 px on its long side (75%) and reads as small pictures floating in a
toolbar; this one sat at 75% median until every cell's ink box was measured. It is now
14 px (87.5%) for anything with a frame or a disc, with 10 px as the floor reserved for
marks that are *supposed* to be small - the tree triangles, the two Xs. A 15 px live area
is not available: half-pixel slack puts every axis-aligned stroke on a half-pixel edge,
which is soft at every scale and is the exact complaint the previous pass was fixing.
`--report` prints the ink box and the padding of every glyph plus the median, so "it
fills the cell" is one command rather than an opinion.

### Why 16 and not 24

Measured, not argued. Sheets were generated at 16, 24 and 32 from the same vector
source and the tightest feature in every glyph was measured (the narrowest stretch
of clear pixels bounded by ink on both sides, scanning rows and columns):

| cell | median interior gap | glyphs with a gap under 2 px |
|------|--------------------:|-----------------------------:|
| 16   | 2 px | 41% |
| 24   | 2 px | 45% |
| 32   | 2 px | 37% |

Enlarging the canvas buys ink, not separation: the design keeps the same ~1/16-cell
gaps at every size, so a 24 px sheet of these shapes is 2.2x the bytes for the same
legibility (and 24 is a 1.5x scale, which puts half the stems on half-pixel
boundaries at 100% - soft, not bigger). Conclusions:

* **16 px stays the on-screen size** for the tree, toolbar and grid. It is also
  what SSMS uses; a 24 px glyph would push the tree row to 28 px and the toolbar
  past 36 px, which is the opposite of the current "less chrome" pass.
* **HiDPI is a second sheet at 32 px**, an exact 2x: 1 px strokes become 2 px with
  both edges still on whole pixels. The app picks the sheet from the monitor scale
  and the zoom level; it never magnifies 16.
* What actually limits legibility is the *design*. The glyphs whose meaning lived in
  a 1 px gap - `connect`, `disconnect`, `key`, `column`, `procedure`/`function`,
  `warning`, `logo` - read as blobs at 16 and would have stayed blobs at 32, so
  they were redrawn on the same 16 grid rather than upscaled: the plug is a solid
  body with 2 px prongs instead of a keyline shell, the key is a 2 px shaft with a
  2.8 px bow hole, `column` is a 3 px band edge to edge, `procedure` and `function`
  are solid tablets with the play mark / arrow *knocked out* rather than marks
  drawn inside a 1 px page, and the warning's `!` is 2 px wide. The metric above
  only moves 44% -> 41% because it averages over simple glyphs too; the change is
  visible per glyph, which is the point.

Redrawn for the same reason, once the shapes were measured rather than admired:
`refresh` is three quarters of a ring with a gap in front of its head (a closed
circle with a triangle parked on it is a target, not a turn, and says nothing
about direction); `database`'s rim is a squashed ellipse whose widest ink lands on
the same columns as the body's sides (a circular rim 1 px wider than the body reads
as a hat on a glass, and a round top reads as a spool); the tree's collapse marks
are solid triangles that are exact rotations of each other about (8, 8), so a row
cannot appear to shift as it opens.

`python3 tools/mkicons.py --cell=32 out.png --report` prints per-glyph ink,
antialiasing counts, ink box and padding, and flags any glyph that has eaten into
the margin; `--cell` scales the geometry, so use it for the DPI sheet, not as a
substitute for designing on the larger grid.

## Menus, columns, scroll bars

Each of these is a decision, not just a diff, and each is asserted somewhere in
the session or the suites.

* **A menu is measured, not spread.** The menu bar's titles were equal shares of
  the window, so "File" was given the space "Connection" needs and every menu
  opened to one fixed width. Each title is now `advance + 24 px`, a spacer takes
  the remainder, and a menu is as wide as its longest row plus its shortcut
  column. A menu wider than its content reads as padding, and at 980 px the old
  layout had started putting the titles' words on top of each other.
* **The second click on a title closes the menu.** The press closed the menu and
  the release reopened it, so no click ever collapsed a menu - and a title that
  stays lit after its dropdown vanished is a lie about state. The decision is
  made once, on release, comparing the *menu index* the title wants against the
  tag of whatever menu is open (not against the node index, which changes when
  the dropdown is rebuilt).
* **Grid cells are left-aligned, all of them.** Right-aligning numeric columns
  leaves a hole at the start of every numeric column and makes a narrow column of
  short numbers read as if the value belonged to the column on
  its left. The row-number gutter is the only right-aligned cell, because it is
  a label rather than a value.
* **A column edge is 7 px wide, not 1.** Dragging a column is the only way to
  see a value that the auto-measure clipped, and the separator it grabs is one
  pixel. The grab is 3 px either side of the line, which leaves the middle of
  every header cell to the sort click. Widths are remembered per tab (two tabs
  can show different result sets), and a new result set is measured fresh.
* **The editor owns a scroll bar.** The wheel scrolled, but a long script gave
  no way to jump to the middle and no sign of how long it was or how much of it
  was on screen. The bar is computed while painting and hit-tested by the press
  code the next frame: pressing the track pages three quarters of a view,
  pressing the thumb drags it, and neither moves the caret, which is what makes
  it different from a click anywhere else in the panel.
* **`Ctrl+Ins` copies and `Shift+Ins` pastes**, in the editor, the messages pane
  and the find field like everywhere else in SSMS. `Ctrl+Shift+Ins` cuts.
* **A statement that changes the catalog reloads the explorer.** The reload
  happens on a statement that lexes to CREATE / ALTER / DROP / TRUNCATE / RENAME,
  and only if that statement did not fail. Only levels that were already loaded
  are re-read, so one statement cannot turn the catalog into a full scan of a
  server.
* **A reload keeps the branches that were open**, by path rather than by
  pointer - the nodes it re-reads are new objects. Otherwise the automatic
  reload folds the tree up under you every time you run a
  CREATE.
* **An error names its line, the gutter marks it, and the message is a link.**
  The engine's line number (its structured field when it has one,
  the message text otherwise) is turned into a document line - the line the
  *submitted* text starts on is added back, because a selection is numbered from
  its own first line - and that line gets a red rule on the gutter border with
  its number in the same colour. Clicking the row in the Messages pane puts the
  caret on it and hands focus to the editor.
* **The demo engine counts lines, it does not guess.** The in-memory catalog
  counts the newlines in front of the object it is complaining about; a wrong
  line sends the reader hunting for an error that is not there, so when it
  cannot find that object in the submitted text it leaves the line out of the
  message and out of the gutter.
* **Nothing is discarded without being asked about first.** Closing a tab with
  edits in it, `Ctrl+W`, a tab's context-menu Close, "Close Other Tabs", `Alt+F4`
  and the window manager's own close button all ask first.
  There is one dialog frame rather than two, because closing a tab and quitting
  need the same thing: a scrim that owns the pointer, a panel measured from its
  own sentences, and buttons measured from their labels. Modality is a property
  of the view model, not a flag every handler remembers to check - the scrim is
  the last overlay in the tree and the hit test walks children back to front, so
  while the question is up the pointer physically cannot reach anything under it.
  The keyboard is gated separately, because a keystroke does not go through a hit
  test. `Tab` and the arrows move the focus ring, `Enter` takes the default, a
  press on the scrim is the answer that changes nothing. The default is the action
  that keeps the text: "Save", which writes the buffer to the file the tab already
  knows, or - if it never had one - opens the path box seeded with the tab's name;
  "Save All" does the same for every dirty tab and then exits. Quitting is asked once
  with the count of tabs at risk, not once per tab, because the answer is the
  same for all of them.
* **The window manager gets the same question.** RGFW latches a close request in
  a flag the host can clear, so the desktop loop vetoes it, asks, and lets only
  `A.quit` end the run. Without that, `Alt+F4` and the title-bar `X` are a
  discard button that bypasses everything above.
* **No fade-in, on purpose.** A dialog whose buttons are still moving is a dialog
  the user is already reaching for, and a timed fade would tie the screenshot
  session to the clock for nothing.
* **The panel is measured and placed every frame, not once at open.** A dialog
  positioned when it opened and left there is a dialog whose buttons are in the
  wrong place after a resize - and a hit test against the old rectangle answers
  nothing when clicked. The session resizes the window with the question up and
  asserts the dialog survives it.

## Alignment, handles, and letting go of Shift

The contracts below are each pinned by a test written against them.

* **A cell belongs between its separators.** The column loop advances the x
  cursor and the index in one step (`cx += colW[c++]`), so every value is drawn
  inside its own column and the last column is not cut in half.
* **The tail of a long line is drawn.** Painting begins at the first byte inside
  the view and budgets out to the right edge. A line containing a tab is the
  exception and has to stay drawn from its beginning: a tab stop is measured from
  the start of the line, so starting part-way through would put the stop in the
  wrong place.
* **A scroll bar, on either axis, for whichever pane scrolls.** The widget that
  owns a scroll offset owns its bar: the geometry is computed while painting and
  read by the press code on the following frame, so no part of the layout tree
  knows a bar exists. Pressing a thumb grabs it where it is (pressing an
  80 px thumb at its top would otherwise jump the view by 40 px before the user
  has moved anything); pressing the track pages three quarters of a view; a thumb
  never shrinks below 20 px, because a thumb you cannot grab is not a thumb.
  `ui_grid_geom()` is asked by the painter, the wheel clamp and the hit test the
  same question, so a thumb cannot be grabbable at a place the drawing never put
  it.
* **A bar is a handle, and the cursor has to say so.** Grabbing a bar beats
  grabbing a column edge, because the bar's band is narrow and exact while a
  resize edge only matters where there is a column to resize.
* **The row-number gutter is not a column.** It has no resize edge: its width
  follows the number of digits, and a handle placed exactly where a user meant to
  click a cell is worse than no handle. The session drags at the gutter's right
  edge and asserts `gutterCol 56`.
* **Letting go of Shift is not part of the selection.** The modifier mask a key
  event carries is the host's idea of what is held *at that moment*, and X11's
  KeyRelease state still names the modifier being released, so the modifiers
  arrive as keys of their own (`UI_KEY_SHIFT`, `UI_KEY_CTRL`, `UI_KEY_ALT`) and
  set and clear their own bit; every other key only carries the mask through. The
  test is a sequence the harness can state: `expect selLen 3` after three
  Shift+arrows, `key shift` pressed and released, `expect selLen 3` (a selection
  is not cancelled by letting go), then a plain click and `expect selLen 0` with
  `expect anchor 19` at the point clicked.

One thing a test of these has to respect: a *double* click arms nothing,
`ui_mouse_release` clears `dragCol`, so only press-hold-move is a column drag.

The harness carries three commands and a handful of state names so the bars can be
tested against the geometry the application computed rather than against pixels
read off a screenshot:

```
bargrab gridHBar        # put the pointer on that bar's thumb and press it
barhold gridHBar 60     # slide the thumb 60 px along its axis
moveid results 55 80    # the pointer at an offset inside a named node
```

A thumb does not move by the pixels the pointer moves: the scroll offset is
`thumb offset / room x (content - view)`, so `barhold gridHBar 60` lands the grid
at `gsx 92`, not at 60. Those numbers are measured from a run and then written
into the script, which is the only way the next change to them is a finding
rather than a surprise.

The messages pane has the same bar and a `msgScroll` the wheel already honours,
but a scripted run logs one summary line per batch, so no session shot can
make it appear. It is there for the case a real server produces: a batch of
notices and errors tall enough to overflow the pane.

## Files: the path box, and the lines that were printed on one band

Open (`Ctrl+O`, File menu, a tab's menu), Save (`Ctrl+S`) and Save As
(`Ctrl+Shift+S`) are one surface: a box with a name in it, the paths this session
has already read or written underneath, and a reason when the answer was refused.

```
Open a query file
  Path   [ build/files/two.sql               ]
  Recently used
    build/files/two.sql        <- pointer here: this row answers
    build/files/one.sql
  No file to open there - it is missing, or that name is a folder.
  Tab: recent   Enter: open   Esc: cancel        [ Open ] [ Cancel ]
```

* **One path in, whoever named it.** A typed name, `Enter` on a marked offer, a
  click on an offer, and the operating system's own picker (`GetOpenFileName` /
  `GetSaveFileName` where there is a shell) all end in `ui_path_apply`. The
  picker's result is put into the box and then goes through the same function -
  there is no second code path that writes a file because a dialog returned a
  string. `sqlo_path_pick` returns `-1` when the host has no shell at all, which
  means *draw your own box*; `0` means the user said no. Those are different
  answers and they do not share a value.
* **The Open box starts empty, the Save box starts with the tab's name.** They are
  different questions: *which file do you want* is not *which file do you have*.
  The seeded name has no extension, because `.sql` is appended by one function on
  the way out - if the dialog guessed too, there would be two places that know
  what a query file is called.
* **Recent paths live in the session.** No `~/.config/sqlon/recent.ini`: such a
  file would be a list of paths that may be unreadable, unwritable, or from a
  different machine, and the box would open by offering them. Deduplicated, moved
  to the front when used, capped, and gone when the process is.
* **An offer is an answer, not a draft.** Clicking a row names the file *and* asks
  the question the box was opened for. `Tab` and the arrows walk the rows, `Enter`
  answers the marked one. Typing over a marked offer starts a new name rather than
  editing somebody else's; clicking the box loads the offer in, selected, so the
  next character replaces it.
* **A refusal keeps the box.** The name stays - it is the thing to correct - and
  the reason goes under it. The reason does not repeat the name: the name is in
  the box, directly above, and a sentence long enough to carry a path is a
  sentence the panel cuts in the middle of a word. The status bar, which has
  room, still names the file in full.
* **The connect form's file box still has no Browse.** The box a Browse would
  answer exists (`ui_path_native`), but the app holds one dialog at a time: opening
  it would put the half-filled form away. What is missing is a way to set a dialog
  aside, not another file picker.

The panel is built from the lines it has to draw, and two of them were drawn on
top of each other until it was measured. `ng_text_draw`'s `y` is the **top** of
a line, not its baseline, so the "Recently used" label placed at one line-height
below the box's own label line was sharing a band with the first offer - whose
highlight rectangle, painted after the label, ate the top of it. The same thing
happened to the reason line in a Save box with nothing offered: the panel had
reserved no line for it, so the refusal printed straight over
`Tab: recent  Enter: save  Esc: cancel`. Both are now layout invariants a script
fails a build over - `labclear`, `rowclear`, `errclear`, `hintclear` - and the
panel is measured against the sentence it is refusing with, so wording can never
outrun the box (`errfits`).

The dialog is painted *over* the layout tree, so `layout` cannot name any of it.
`dump` now reports its own rectangles - `mPanel`, `mField`, one band per offer in
`mRows`, `mReason`, and `mHot` for the row the pointer is holding open - which is
where `tools/regions.py` gets them. A rectangle the dialog covers is dropped from
the region list with the reason `the open dialog paints over this rectangle`: a
crop of the editor taken while a panel sits on it is a sample of the panel.

What that measures on `83-open-hover` (and it is worth writing down which numbers
it will not give): field `#1e1e1e` L=0.0130, panel `#2c2c2f` L=0.0254 at its top
and `#28282a` L=0.0214 at the height of an offer (it is a gradient, so both are
sampled as bands in the 16 px right margin, not as whole margins), an offered row
`#29292b` L=0.0223, the same row under the pointer `#343437` L=0.0346, a row
selected from the keyboard `#0f4e80` L=0.0711. Offer-to-hover is 1.17 by colour
step alone - soft, but something is drawn; the same two surfaces measured on a
selected row are not adjacent in that shot, so the honest number for the
keyboard state is computed from their measured luminances: 1.67.
The path typed in the field measures 7.64 against the field, which clears the 4.5
bar. The offer labels and the refusal line are **not measured**: at 12 px the
glyphs are 84% and 42% of their own crop, so the tool refuses to name a ratio for
a colour the theme never had, exactly as it refuses for sub-pixel text elsewhere.
Nothing in this theme was changed to chase those numbers; the shot that shows the
hover state is `83-open-hover`, and the shot that shows the keyboard state is
`85-open-recents-first`.

The session that tests this is `test/scripts/file.script`. The harness can put a
file on disk (`write <path> "text"`), make a folder, and take a file away again,
so the test is not the dialog alone: it asserts that bytes written by the app come
back out of the editor, that the tab keeps the file's stem as its title, and that
an offer which has stopped existing is refused in the box rather than opened as an
empty tab. Files live in `build/files/`, which is deleted before each run.

## Files as arguments, and the status bar

`sqlon orders.sql` opens the file in a tab named `orders`; several names open
several tabs. Nothing about that is interesting until you ask what happens to the
tab that was already there. The app starts with one empty tab (`SQLQuery1`, no
query in it), and the first file named takes that tab - but only while it is
still untouched: no path, no bytes, nothing modified. A second file gets a tab of
its own, and a name that turns out not to exist leaves the untouched tab exactly
as it was, because the read happens before any tab is assigned.

One file, one tab. Opening a name that is already open brings that tab forward and
says so; it does not create a second tab. Two tabs on one file is a quiet data
loss: whichever one saves last wins, and nothing in the window tells you the other
went stale.

**A path comparison is between files, not spellings.** The picker answers
`C:\dir\orders.sql`, `sqlon orders.sql` gives a name relative to the folder it was
typed in, and that filesystem capitalises nothing - so a comparison between
spellings never fires for the normal way of naming one file twice.
`dat_path_same` folds
what carries no meaning: the working directory, `.` and `..` segments, a doubled or
trailing separator, the direction of a separator, and - only there - case. A name
too long to normalise is answered *not the same*, because a wrong "same" is the
answer that loses work and a wrong "different" only costs a tab.

The fold is lexical on purpose. It asks the filesystem for one thing, the working
directory, so it still answers about a file that does not exist yet - which is every
Save - and the answer does not change when somebody moves a link under it. That is
also its limit, stated rather than hidden: a symlink and its target are one file the
fold calls two. Following links would need the file to exist and would make the
answer depend on the state of the disk, and what is left unfixed is one duplicate
tab, the shape the rule exists to prevent. It is a knowingly incomplete rule, not a
complete one with a hole in it.

Coverage: the 21 checks `test/test_host.c` gained (24 where the Windows-only
rules compile) - every folding rule, the case rule that
exists only on Windows, a `..` that would climb above the root, a relative name
against the same name written out from the root, and both refusals (a name too long
to hold is not normalised, and two names that will not fit are not called one file).
In `test/scripts/file.script`, a point that opens `build/files/fromdisk.sql`, then
opens `build/./files/fromdisk.sql`, and asserts that the tab count has not moved,
that the tab in front is the one that was already there, and that its recorded path
is still the name it was opened with rather than the spelling that found it. The
status line says *was already open - its tab is in front*.

**The arguments are not in the encoding the program uses.** On Windows `argv[]`
is the ANSI code page. Every path in this program is UTF-8: the file layer opens
UTF-16 (`_wfopen`) and the native dialogs answer in UTF-16. So `SQLon café.sql`
arrives as bytes that name a different file, or none. `sqlo_host_argv` re-reads
the wide command line (`GetCommandLineW` + `CommandLineToArgvW`) and converts it,
and `dat_utf16_to_utf8` *refuses* rather than clipping: it returns -1 and leaves
an empty buffer, because half a path is a path to something else and a caller
cannot tell a truncation from an answer. `dat_file_open` then returns NULL if the
name cannot be held.

That half is checked by running it. `checkwin` builds `test/test_argv_win.c`, runs
it under wine with a file whose name is `sqlon` plus an e-acute spelled in
octal bytes, and asserts four things: the name comes back as typed, the accent is
the bytes `c3` (UTF-8, not the code page), `dat_file_read` opens it, and the file
's bytes come back. It also asserts the .exe imports `GetCommandLineW`,
`CommandLineToArgvW` and `GetOpenFileNameW`. Without wine the target prints
`skip` and says what is therefore unknown: the imports show the question was
asked, not what it answered. Running that test is what found a bug in the
converter - the path that clipped wrote no NUL terminator, so every caller that
reads the buffer as a string (`_wfopen`, `OPENFILENAMEW`) kept reading past the
name into whatever followed it.

`checkwin` now runs a second Windows binary: `test/test_host.c` itself, compiled by
mingw and executed under wine, 106 checks. The path fold's Windows half - the case
rule and the separator rule - exists only in the `#ifdef _WIN32` branch, so on Linux
those checks do not merely not run, they are not compiled. Running the same file
there is what makes the claim in the paragraph above more than a compilation. It
also caught something about the test rather than the app: `remove()` and `stat()` on
Windows are the C library's ANSI entries, so a test that deletes a UTF-8 name with
them unlinks a mangled name and leaves the file behind. The test now removes and
looks up names the way the app opens them, through the converting layer, and says so
in a comment - a failure caused by a test's own helper is worse than no test.

**The status bar had stopped reporting.** `a->status` is written by about forty
places in `ui.h` - every query, every connection attempt, every file the app reads
or refuses. `ui_update_labels` never read it: the status bar's left cell showed
`Connected: SQLon demo`, the same sentence the toolbar already shows at the
other end of the window. So the app had a channel for telling you what the last
action did, and it went nowhere. It is drawn now, in the cell that was duplicating
the toolbar, and 102 of 104 screenshots moved. That is the cost of the change and
the number is the number: it is also the proof that nothing else was drawing it.

The cell is 480 px wide where it had 300, which is the width a sentence with a
file name in it needs; the `layout` dump shows the spacer taking the difference
and the `Ln/Col` and tab-name cells not moving by a pixel. Labels in this
viewmodel are fitted to their node by *cutting* them, mid-word, with no ellipsis,
so a too-long sentence is not ugly but wrong: `Could not read that fi`. The
harness therefore reports `stfits` - the advance of the sentence against the
width of the node it will be drawn in - and every point in `file.script` and
`args.script` where a file refusal is on screen asserts it.

That fixed, the sentences stopped repeating themselves, because a 480 px cell and
a 900 px panel do not carry the same length of text:

| where | width | what it says |
|---|---|---|
| Messages panel | ~900 px | `Could not read args/nope.sql - the file is missing, or that name is a folder.` |
| status bar | 480 px | `Could not read that file - it is missing, or it is a folder` |
| the path box | 520 px panel | the name is already in the box, one line above the reason |

One question, answered once, in the place that has room for the part that needs
room. `test/scripts/args.script` (shots 105-109) starts the app with five names -
one good, one with an accent in it, the good one again, one missing, and a folder
- and asserts two tabs, neither modified, the accented one titled `café`, the
duplicate refused as a second tab but its tab brought forward, and two refusals
sitting in the Messages panel with their names on them.

What was not measured: the status line's text is 11 px sub-pixel-rendered, so
`contrast.py` cannot grade its ink, same as every other label at that size. What
is arithmetic rather than pixels: the theme draws it as 240,240,240 on 0,105,175,
which is a 5.3:1 ratio. The baseline was 104 shots then: 81 for the window,
18 for the path box, 5 for the arguments; the picker session below adds 7.

## The system dialog answers, and the app does not ask again

Reported from Windows: **Save As** ran the system save dialog, the user named a
file, and then the app drew its own path box headed **"Open a query file"** —
refusing to open a file that had just been named.

A single modal slot would be the wrong shape here: `ui_path_native` asks the
picker, and an answer that opened a box by reading `a->modal.ask` would take the
question from whichever dialog last stood in that slot - a Save would put up an
Open box, ask it about a file a save dialog only ever *names*, never writes, and
the box would answer "No file to open there - it is missing, or that name is a
folder."

The shape is a slot-free answer. `ui_path_answer(a, ask, tab, path, pathSz,
err, errSz)` is the one answer — open or write, `.sql` applied on the way out,
a reason handed back instead of printed — and it is called by the box
(`ui_path_apply`) and by the picker (`ui_path_picked`) alike. There is no
`ui_path_set_field`: a name that a picker has already settled does not need a box
drawn around it to be acted on. A **refusal** does still open the box, seeded with the
name the picker gave and the reason under it, because the name is the thing to
fix; and the box is opened with the question that was asked, passed in, not read
out of a slot.

Two things came out of writing the test:

* `sqlo_path_pick` returns **-1** when the path the user chose
  did not fit the 320-byte buffer this program holds names in, which sends the
  caller to its own path box: the only place in the app where a name can be
  shortened.
* Saving names the tab. A Save
  re-titles the tab from the file it wrote, in both directions: `Save As` to a new
  name renames the tab, because a title that outlives it names a file the tab is
  no longer writing to. The generated tab names are `SQLQuery1`, `SQLQuery2`;
  a bare `SQLQuery` is never a tab's name.

The coverage is `test/scripts/pick.script` (shots 98-104, 46 assertions) driven by
two harness commands, `picksave <path>` and `pickopen <path>`, which hand the app
a name exactly as `sqlo_path_pick` would on an answer. The assertions that pin
this are `expect modal 0` after a pick that worked (no box was drawn)
and `expect modalask 1` after a refused *save* pick — the box comes back asking
about writing, not about reading. `test/scripts/args.script` moves to shots
105-109; renumbering it changed no pixel.

What is not covered: the system dialog itself is not in the script, and no
assertion here claims anything about it. `make checkwin` is where that half's
plumbing is checked (the imports, and a name with an accent surviving the command
line). The `ask` value that reaches the dialog title is checked in C; what a user
sees in the Windows title bar of that dialog is not.

The scratch-folder cleanup covers both folders: the scripts run with `$(BUILD)`
as their working directory, so the folder they name — `build/files/` — is
`$(BUILD)/build/files`. A run that reads a file a previous run wrote is not
testing that the app can open a file, and the refusal tests fail *open*: a folder
that survives makes "this name is not there" stop being a refusal.

## Saved connections, kept in a file a person can read

The connect dialog opens with the servers you have
typed before - SQL Server Management Console does that, and so does the app:
they are kept in a text file in the folder the OS keeps settings for:

```
%APPDATA%\SQLon\connections.ini        Windows
$XDG_CONFIG_HOME/sqlon/connections.ini  otherwise, ~/.config if that is unset
```

What the app writes - these are the bytes `dat_conn_serialize` produces, with
three connections in it, most recent first:

```
# SQLon connections, most recent first.
# type=sqlite needs file=; type=sqlserver needs server= and may have
# auth=, user= and database=. No password is kept in this file.
[connection]
type=sqlite
file=/home/ab/sql/orders.db

[connection]
type=sqlserver
server=tcp:lab01,1433
auth=sql
user=sa
database=SQLon demo

[connection]
type=sqlserver
server=localhost\SQLEXPRESS
auth=windows
database=Wide World Importers
```

The format is text because a format only the app can read is a lock-in for
something this small: the three comment lines name the keys, say outright that no
password is kept, and a section can be deleted in an editor. `dat_conn_serialize`
is the only thing that produces those bytes and it has no key that would write a
password; `test_conn.c` asserts that against a record built with one. A
`password=` line found in the file - added by a hand, or left by an older build -
is **not** used, and the read reports it. Silently obeying it would be a leak;
silently dropping it would be a lie.

Where the list lives, and what a row of it does:

```
  [ SQLite (one.db) ]                 open: its tree, with a "close it" plug
    Tables
      ...
  one.db                              shut: saved, drawn back, same plug
  lab01 · SQLon demo            with "open it" on the row's right edge
  localhost\SQLEXPRESS · Wide Wo     (the pane is 280 px; hover gives the rest)
```

* **The saved connections that are not open are rows in the Object Explorer**, below
  the trees of the ones that are. A second place to look for them - a list inside
  the Connect dialog - is a place you have to open before you can find out
  what is shut.
* **Only the plug acts.** On a shut row it connects; on an open connection's root it
  closes that connection, not whichever tab is in front. Pressing the name selects
  the row and nothing else: the name says which connection this is, and a row that
  connected the moment you looked at it connected before you had decided. The hover
  light sits on the button for the same reason - lighting the row says the row is the
  control.
* **Nothing says "(disconnected)".** The row is drawn back and it carries a plug;
  those are two indications, and the sentence was a third that took width from the
  name.
* **A saved file is named, not pathed**, and the hover gives the path back. The pane
  is 280 px and a path is mostly directories, so the row reads `one.db` and resting
  the pointer on it shows `conndb/one.db`. The same hover answers for any row whose
  name the drawer had to cut - `localhost\SQLEXPRESS · Wide World Importers` does not
  fit, and two rows cut to the same beginning are two rows a person cannot tell apart.
  A row that fits gets no tooltip: its name is already the whole answer.
* **Right-clicking a shut row gives two items**: connect, or stop remembering it.
  Forgetting rewrites the file in the same breath, because a connection forgotten in
  the window and back tomorrow is a row that comes back to be forgotten again.

Four decisions inside the list:

* **Same server and same database is one row**, whichever login typed it. The
  address is the thing being offered, and two rows that reach the same place are
  two rows to read before noticing they are one.
* **Newest first, capped at 15 kept.** The explorer lists every shut one of them;
  the tree scrolls like the trees above it, so the cap is on what the file holds
  rather than on what a panel has room for.
* **A short window takes the space out between the form's rows**, down to 4 px, and
  never a row itself: measured at the usual 12 px the eight-box SQL Server form is
  547 px tall and its Connect button falls off the bottom of a 560 px window, at 4 px
  it is 491 px and everything is on screen.
* **Clicking a row fills the form, it does not connect.** The form shows what will
  be connected, and for a SQL-authentication record the one box the file cannot
  hold - the password - takes the focus, with the status line saying so:
  *that connection needs its password*.

The form's focus ring is the boxes it has plus the Browse button in the half that
has one; the buttons are what Enter and Esc reach. There is no list inside the
dialog to tab through, and `brSel` says when the ring is on the button: a control
the pointer can press and the keyboard cannot reach is half a control.

Coverage: `test/test_conn.c` (73 checks: the label format, the dedup rule, the
cap, serialise/parse round-trips, hand-edited files, CRLF, unknown keys, a
password line rejected, values trimmed, over-long files refused);
`test/scripts/conn.script` (shots 110-119 and 156-161: the list read out of the
file, the form opening on SQL Server for a new connection, a connect that saves,
the dedup as one row, the eight-box form in a window half as tall, the ring walked
from the keyboard, a failed connection not saved, and `diskpw 0` next to
`conndisk 1` after connecting with a password); and `test/scripts/offconn.script`
(shots 300-308: three saved records listed greyed, the plug connecting a file, the
plug opening the form at the password box for a record that cannot hold one, the
name not connecting, the path coming back on hover, a name too wide for the pane
coming back on hover, the menu, and forgetting one).

Two of those assertions pin contracts:

* `ui_field_kill` clears the anchor whether or not there was anything to kill:
  Ctrl+A, then type, clears the selection *and* the anchor - select all in an
  *empty* box, then type `abc`, and the box says `abc`.
* `ui_modal_open` clears the panel geometry: a freshly opened dialog carries no
  `pw`/`ph` from the last one. A dialog that has not been laid out has no
  geometry, and `mrec`/`mclick` refuse with that sentence when asked about one -
  a stale rectangle from the last dialog sits outside the new panel, which reads
  as cancel.

Every suite runs the headless binary with `SQLO_CONFIG_DIR` pointing at a scratch
folder, seeded from `test/conn/connections.ini` for the scripts that draw the
list. Without that the recorded screenshots would show whoever runs the tests
which servers they last used, and the runs would overwrite them. What is **not**
tested: the real config folder itself, writing it on Windows (the Windows build
compiles the same code and `dat_config_dir` reads `%APPDATA%`, but nothing runs
the app under wine), and a file that becomes unwritable between the connect and
the write - the C suite checks the refusal and its reason, not the disk filling
up mid-session.

## Pointing at the file instead of typing its name

The SQLite half of the connect dialog asks one question: which file. A name a
person can point at should not have to be typed, so the row has a **Browse** button
beside the box.

It is drawn on the box's row and it takes its room **out of the box**: the pair is
exactly as wide as the box was, so the panel never learns there was a change, and
switching to SQL Server does not slide a dialog that grew sideways onto whatever is
behind it. A dialog that changes shape when you click a type is a dialog whose other
half moves.

The name arrives through one function, `ui_conn_picked`, whoever named it - the
system's own dialog, or a script standing in for one. That is what makes the rules
below hold for both, and it is why the button's answer cannot be a second copy of
the box's rules:

* **A name too long for the box is refused, not cut.** *that file's name is longer
  than this form can hold*, and the box keeps the name it had. Half a path opens a
  different database, or none, and the box would say it was the one pointed at.
* **The system dialog has three answers and they are different.** 1 named a file,
  0 the person backed out (so nothing changes - a search given up on is not a
  file), -1 this build has no shell to ask, or the name it was given was too long to
  hold. -1 prints its reason on the line where the form already explains a failed
  connection: a form cannot open a second modal on top of itself.
* **The filter belongs to the question.** A query file is a `.sql`; a database is a
  `.db`, so `SQLO_PICK_DB` lists `*.db;*.sqlite;*.sqlite3` with all files one
  dropdown away. A picker that hides the thing being asked for is worse than no
  picker. Only a save may finish a name typed without an extension - an open never
  invents a file the person did not name.
* **The button is a stop on the Tab ring**, between the box and the saved list, and
  the legend says so - *Tab: box, Browse or saved* - in the half of the form that
  has it. The SQL Server half has no file to pick, so it keeps the two-destination
  legend: a legend that describes a control that is not on screen is a legend for a
  different dialog. Enter or Space press the button; Enter does not press Connect
  while the ring is on it, for the same reason Enter on a saved row fills the row
  rather than connecting.
* **Typing is the box answering for itself**, so the ring moves back to the box and
  the character lands at its caret.

Coverage: `mclick browse`, `picked <path>`, `expectfile <exact text>` (the whole
rest of the line is the name - a path may contain a `#`, so a comment cannot share
the line), the stats `brOn`, `brSel` and `formErr`, and the `mBrowse` rectangle in
the layout dump. The contrast pass grades this button: its face is sampled where no
glyph reaches (one surface, `#28282a`, against the panel's `#2b2b2d` - the border is
what makes it read as a control), and its 13 px label is reported `not measured`,
like every other label at that size, because sub-pixel glyph rendering leaves no
stroke core to attribute.

What is **not** tested: the system dialog itself. There is no headless way to click
it, so the app is run with the button pressed and no shell to answer, which is the
`-1` path above; the Windows build compiles the picker (`checkwin` asserts the import
of `GetOpenFileNameW`) and the name it answers with goes through the same function
the scripted answer exercises.

## The text size, changed while the program is running

The size is not a compile-time constant. `NG_EDITOR_FONT_SIZE` is the default,
and the size is a property of the window that changes while the program is
running: a person whose eyes were tired does not edit a header and rebuild -
a five-minute errand for a two-point change - and can find the size they
want by looking at it.

**Ctrl+= bigger, Ctrl+- smaller, Ctrl+0 back to the default.** The numpad's own
`+`, `-` and `0` do the same three things; they are keys of their own rather than
the characters, because a numpad reports itself and numlock decides what its
characters mean. The Edit menu offers the same three with the bindings spelled
beside them.

**The steps are the sizes that exist.** The mono face is baked at six of them -
12, 14, 16, 18, 20, 24 - and the text layer answers a request for a size it does
not hold by drawing the nearest one it has. A control that counted pixels would
therefore print 15 and show 14, which is a number that never existed. So the step
asks the atlas for the next size it actually carries (`ng_text_step_size`), and
`edbaked` in the script asserts that the number in the status line is the number
being painted. From 16 the steps are 18, 20, 24: the last one is four px, because
the list is a list and not a fixed increment. At the ends the press leaves the size
there and says so in the status bar rather than wrapping or asking for 11 px that
nothing draws.

**The layout follows the number, and that is measured, not looked at:** row height
21 → 30 → 16 px, character width 9 → 13 → 7, the editor's line-number gutter 46 →
50 → 44. The results grid does not follow, and that is deliberate: it is a grid of
the engine's rows, not of the query text, and its row-number column (56 px) and
first data column (127 px) measure the same at every editor size.

**The size belongs to the window, not to the tab** - it is about the eyes reading
the query, not about the query. Every tab has it, and a tab opened afterwards
inherits it.

### The shortcut was also a keystroke

A window system delivers the character a key types as an event of its own, between
the press and the release. Under Ctrl a letter becomes a control code and is
dropped; a digit and a sign have no control form, so without a test they would
arrive as the command *and* as a `0` or an `=`. `ui_char` ignores a character
delivered while Ctrl is held; Shift is not in that test, since holding Shift is how
half the characters on the keyboard are typed.

The harness' `keydown` / `keyup` name the hold: a modifier is
put down before the key and lifted after it, in that order, because the order
is the only thing that tells Ctrl+0 from a 0. A `key = ctrl` that pressed and
released the key in one line and never lifted Ctrl would leave the app believing
Ctrl was down, and the *next* text the script typed would be read as a shortcut.

### Menu items and their menus

The menu definitions carry four contracts, each of which is already true of every
menu:

- **The item count is `sizeof(arr)/sizeof(arr[0])`**, so the compiler holds it: a
  hand-typed count beside the array lets the dropdown loop stop at a number smaller
  than the array, and the extra items are in the source, in the shortcut table, and
  in the measured width of the panel - and nowhere on screen.
- **The icon column is charged to every item, whether or not it carries an icon.**
  Charging it only to items that carry an icon makes labels of icon-less items start
  at the panel edge while every other label in the same menu starts 24 px further in,
  and the panel is measured 24 px narrower than its own drawing spends: "Make Text
  Bigger" comes out as "Make Text Bigg...". A cut label reads as a name, not as
  something missing.
- **A row with no shortcut does not reserve 36% of the row for a shortcut column.**
  The Connection menu has no shortcuts at all and sits at the 150 px floor width;
  36% of it going to nothing cuts "Disconnect".
- **Two assertions walk all five dropdowns** - `menumatches` (as many rows as the
  definition lists) and `menufits` (every label fits the column it is drawn in,
  measured against the laid-out geometry rather than against the measurement that
  produced it). Both are asked with the menu open, since a dropdown that has never
  been shown has no geometry to hold.

What is **not** tested: no test proves the keys work on a real keyboard. The script
delivers the key codes the desktop host would deliver for them; `ui_key_of`, which
translates a Windows virtual key or an X11 keysym into those codes, is only
exercised by the X11 input test for the mouse. A Windows session that pressed the
physical `+` would close that.

## The minimap: a picture of the file beside the file

`NG_MINIMAP_W` sat in `ng_config.h` for a long time naming a column of pixels
nothing drew. It draws something now: sixty pixels at the right of the editor, one
horizontal bar per line of the query, indented where the line is indented, ending
where the line ends.

Four decisions in it are worth more than the drawing:

**It appears when the document is taller than the pane, and not otherwise.** A
strip that pictures the twenty lines already on screen is a second copy of the
view. And when it is not drawn the text keeps the sixty pixels: the script asserts
`edW 994` with no strip and `edW 934` with one, so the picture is known to sit
*beside* the text rather than on top of it.

**It is refused when the text would be too narrow for it.** Not "when the window is
under 700 px" - the floor is stated in characters, twenty of them, and measured
against the font the editor is actually using. At a 460 px window the strip is gone
and the editor keeps all 294 px it has. A picture of the file is not worth a query
three words wide.

**One bar per pixel of strip height, however long the file is.** A 3,000-line script
has more rows than the strip has pixels; drawing one rectangle per row would put
3,000 rectangles on screen every frame to say what 376 say. So a pixel takes a group
of rows and shows one of them. It shows the *first* row of the group, not the
widest: the widest is the obvious choice and it lies, because a file long enough to
group has a long line in nearly every group, so the strip fills into one solid
column and the gaps between statements - how the eye finds the blocks in a script -
are exactly what disappears. A sample says what the file is like; a maximum says
only that it is wide.

**The syntax palette is thrown away at that width.** Every other line of SQL starts
with a keyword, so painting keywords blue turns the strip into a block of blue and
the shape - the whole point of the strip - stops reading. What still reads at sixty
pixels is the three-way distinction a person actually asks about: prose (comments,
green), code (grey), and the line the tokenizer could not read (red). The bars are
also drawn at reduced alpha: the strip is a picture *of* the text and should look
quieter than it.

Two more, found by looking at the shot rather than the code:

- The viewport's shade was painted last, over the bars. Inside the region the person
  is looking at, the picture went pale. The shade now goes down before the bars and
  only the frame is drawn over them.
- The strip's hover preview is *asked of the press's own function* rather than
  computed alongside it. Written as its own arithmetic - which is how it was first -
  it reproduced the jump and not the clamp at the ends: hovering the strip's top
  border put the preview 17 px up into the tab strip, and its bottom border 14 px
  down into the results pane, drawing a rectangle that promised a pane position no
  press can reach. Measured with `mmPrev`/`mmPrevIn` before and after: the top-border
  hover moved from `y=71` (outside, strip starts at 88) to `y=88`, the bottom from
  `y=523 + 32 = 555` (strip ends at 541) to `y=508 + 32 = 540`. One rule about where
  a press in the strip puts the pane, and the picture can only ever show its answer.

Pressing the strip centres the clicked line in the pane; dragging in it keeps the
pane under the pointer, which is what a scroll bar thumb does for the same reason -
a handle that lags behind the hand reads as broken. The vertical scroll bar is kept
beside it: the strip is context, the bar is precision. Nothing in the strip moves
the caret, and the script asserts that (`caretByte` unchanged after a press there).

Two screenshots in the existing baseline moved when this landed: `48-editor-bar-top`
and `49-editor-bar-dragged`, the shots of a 60-line script in the editor. That is
the strip appearing where it was always supposed to appear, and it is the check that
told us the feature was wired to the real layout rather than to a probe.

The harness grew for it: `fill <n>` puts a generated document in the editor -
comments, keyword-led lines, indented clauses, blank lines, lines of different
widths - because pasting five hundred lines into a script would make the script
unreadable and the document unknowable. `clickmm 80`, `pressmm 20`, `movemm 45 45`
name a point in the strip as a percentage of its height, so the script presses
where the app painted rather than where a header file suggests. The stats
`mmOn`, `mmW`, `mmH`, `mmRows`, `edW` and the `mmRect` in every `dump` are the
strip as it was drawn, not as the layout was intended.

## A box of text

Every question this program asks is asked in a box of text: the file to open, the name
to save it as, the server, the database, the user, the pattern to search for. The box
is a full editor, not a field that only takes types at the end: the arrows move the
caret, Backspace and Delete delete, Home and End go to the ends, Ctrl+A selects all,
and two typed characters after Ctrl+A replace the selection.

The codepoint before the caret is asked for with `ng_u8_step_back(v, caret)`, in
`ng_common.h`, named for the distinction: `ng_u8_prev` walks back from *inside* a
codepoint, and a caret sits *between* codepoints - for ASCII the byte at a boundary is
not a continuation byte, so `ng_u8_prev` answers "here" and the caret stays where it
was. The wrong helper is one character wide and reads as correct until the text is
non-ASCII, where it splits an accent.

**The box is one thing.** `libs/ui/ui_field.h` holds the model: `ui_field` - the value,
the caret, the selection anchor, whether the text is hidden, the rectangle the box was
drawn in and the scroll position it was drawn with - and the editing rules over whole
codepoints: step, word motion, Home/End, the two deletions, kill-word, select-all, the
range and the text of a selection, insertion that refuses newlines and truncates a value
arriving in bytes on a codepoint boundary rather than in the middle of a character. It
draws nothing and knows no key codes, which is what makes it testable without a GPU.
`ui.h` keeps the three things that need the screen or the keyboard: `ui_field_key` (key
codes to model calls, returning 0 for Tab/Enter/Escape, which belong to the form rather
than to the box), `ui_field_view` and `ui_field_hit_at` (pixels to codepoints), and
`ui_field_paint`, the one painter the dialogs, the path box and the find bar share. The
word definition the motion rules use is `ng_word_is`, also in `ng_common.h`, shared with
the editor - so Ctrl+Left means the same thing in a query and in the path box beside it.

**A box that answers keys has to answer the pointer with the same caret.** Two defects
were in that. The click test measured the text from its own start while the draw measured
it from the scroll offset, and the offset was a local inside the draw, so neither could
see the other: a click 20 px into a box scrolled to the end of a 75-character path put the
caret on byte 3 - a character that is not on screen. The scroll position now lives on the
field, is computed by one function that brings the caret into view by the least movement
that does it, and is read by both the click test and the draw. The harness measures the
agreement as `hitdev`: how far the caret the click chose sits from the pixel the pointer
was on, as the draw would put it. It is 2-4 px, which is half a glyph.

The other half is timing. The caret lands on the button's *press*, not its
release: a caret that arrives on the release cannot be dragged with. The modal and
find-bar nodes have an
`onPress`, following the editor, which has had one all along: the press puts the caret
down, a move extends the selection from where the press was, and the release only ends the
drag. Everything else in a dialog still answers on the release, where moving off is a way
of taking the answer back - the buttons, the paths the box is offering, the saved
connections.

**The find box has the keys and the document has the shortcuts.** The four keys that
name a piece of text (select all, copy, cut, paste, and the Ins-block that means the
same three) belong to whichever box has the keyboard, not to the global shortcut
table: `ui_key` runs the global shortcut table before it dispatches by focus, so a
global Ctrl+A in the find bar would select the whole query, move the focus to the
editor, and the next character typed would replace every word of it - while the errand
was one letter in a search.

Coverage: `test/test_field.c` (51 checks - the UTF-8 convention the motion rules are
built on, deletion that does not split an accent, values arriving too long and being cut
on a codepoint boundary, the empty-box Ctrl+A case that does not eat the next
character typed) and `test/scripts/box.script` (16 shots, 84 state assertions): the keys in a box
opened on a value it was given, a double click taking the word under the pointer, clicks
near both edges of a scrolled box, a press and a drag that follows the pointer and
survives the release, the box that hides its text - whose squares give no honest x-to-
caret mapping, so the pointer puts the caret at the end and the keyboard does the rest -
and the find pattern corrected in the middle instead of retyped.

The find
box's text starts 8 px inside the box like every other box, and its caret
is the same 2 px bar the dialogs draw: the box is drawn by one painter.

### The boxes' keys

**A caret that does not blink is a caret that does not say anything.** The rule of
this program is "a caret that does not blink is a caret that does not say `the
keyboard is here`", which the editor obeys, and the boxes obey it through one rule:
`sqlo_caret_on` in `src/editor.h`, which the boxes reach through `ui_caret_on` and the
document's caret asks directly: `NG_CARET_BLINK_HZ` and `NG_CARET_HOLD_MS` read from
`ng_config.h`, the same constant `sqlo_ed_hold_caret` uses instead of a second copy
of `600.0`. A box redraws sixty times a second whether or not anything moved, so the hold
cannot be measured from a clock the box keeps: `ui_caret_tick` compares what the caret did
last frame - which field, which index, how long the value, where the anchor is - and
restarts the grace period only when one of those changed. The harness reports the rule as
`caretOn`, and the shot pair `153-caret-held` / `154-caret-away` is the pixel proof: the
same frame of the same dialog, 28 pixels apart, in a 2x14 box at (475,340) - the caret and
nothing else.

**A release is not an answer.** Select text in a dialog's box, keep the button down, come
up outside the panel: the dialog must stay open, taking nothing with it. The panel's hit
test reads the coordinate the pointer is on now, and outside the panel means cancel -
which is right for a press and wrong for the end of a drag, because the pointer left the
box, not the question. A release that arrives while a field drag is in flight ends the
drag and answers nothing, in the modal and in the find bar alike. Reverting the guard
says what it did: `modal is 0, expected 4` and `findOn is 0, expected 1`.

A release tests a handler only if it lands on the node that owns it: a release over
the *editor* node never runs the find bar's handler, and an assertion passes on a bar
that has simply never been touched.

**Text does not draw outside the box.** `ui_field_paint` bounds its character loop with
`maxw`, and the painter asks the GPU to clip: without the clip the glyph that goes past
the limit is emitted before the loop notices. Measured with a 216-character value in a
426 px box: 146 text pixels drawn left of the box's left edge at 427, reaching x=347 -
past the panel's own border at 405, out on the scrim outside the dialog. With the clip,
0.

**Insert means nothing.** Bare
`Insert` does not paste; `Shift+Ins` is the paste, which is the pairing
the box's other clipboard keys use. `Ctrl+Ins` copies: the shortcut table maps it, and
the script proves the loop closes (Ctrl+A, Ctrl+Ins, Ctrl+End to deselect, Shift+Ins:
14 characters become 28).

The clip is `144/145/146`: the same long path, cut
at the box's border. The blink is `11-find`: the find bar's caret is on the editor's
clock, and this frame happens to sit in a different half of it.

## The caret in a scrolled box

A path longer than the box is the normal case, not the edge case: the Connect
dialog's "Database file" box is 426 px and a script under *Documents* is longer.
The box scrolls to keep the end of the name - the part being typed - in view, and
it had started drawing the glyphs from a position that charged that scroll twice:
the substring already begins at the character the cut falls on, and it was also
moved left by the scroll. The letters slid out of the box to the left; the caret,
the selection band and the pointer's hit test, which all compute a character's
pixel as `box + advance - scroll`, stayed where the click had put them. A caret
against the right border, a hundred pixels right of the last letter, with a strip
of selection colour next to it - ink that was not next to the text it described.

One origin now, recorded in the box itself (`drawX`, `drawW`, `caretX`) so a test
can ask what the drawing did instead of recomputing it:

```
field[0] ... view=89,13 rect=427,335 426x24 draw=435,409 caretX=843
```

The letters end at 844 and the caret is at 843: the last letter of that name lands
on the box's inner edge, so the caret steps inside it to stay off the border. The
gap is asserted in `box.script` as `caretext` - the distance between the caret the
draw made and the end of the text the draw made, with the caret at the end of the
value, which is the state a person is in while typing: **1** in the path box and
**0** in the find bar's box (336 px of letters in a 220 px box). Restore the
double charge and the same two assertions read **88** and **336**.

The assertion compares `caretX` against the number
the draw call was given, not a `drawX` computed beside the draw call: a record that
disagrees with the drawing it claims to describe is a second opinion, and the two
agreeing proves nothing about pixels. `drawX` is the argument passed to `ng_text_draw`.

## The second box: replace

The find bar has two boxes, and the bar is 74 px tall:
the pattern above, the string to write below, and `Replace` / `Replace all` at the
right end of the lower row. `Ctrl+H` opens the bar with the caret already in the
second box, `Ctrl+Shift+H` replaces everything in one go, and Enter in the lower box
replaces the selected match and selects the next - so holding Enter walks the matches
one at a time, which is the nearest thing this has to asking each time without a
modal in the way. `Replace all` opens one undo group, and the document's own
coalescing does the rest: ten thousand replacements come back with one `Ctrl+Z`,
which `r4-undo-one-step` asserts by putting the whole document back.

**A button named Replace does not write over text it never showed as a match.** The
selection has to *be* the pattern, byte for byte under the case rule, or nothing is
written: the search moves to the next occurrence, selects it, and says so. The first
press of the button on a document where nothing matches that criterion therefore
selects, and the second one writes - which is what `r5-refused-then-replaced` shows.
The guard is not decoration: with the test for it mutated away, three assertions fail.

**Match case is a control, not a drawing.**
`findCase` is read by the search and written by the click: the square shows a tick or
its absence, and clicking it changes it. A control that displays state nobody
can change - every search running case-insensitively while the box looked ticked -
is a lie on the bar. The flag is a pinned statistic. The test for it and the test
for the second bug are one script:

**Clicking Match case does not close the bar.** The rule this bar has is "a click on
anything that is not the pattern box takes the bar away", and a press on a control is
exactly the case that rule must not answer: the square toggles on the press, and the
release must not read "not the box, so dismiss", or the bar vanishes under the pointer
and the next click, aimed at `Replace all`, finds no bar to click on. The press
records what it landed on and the release honours it. Mutating that record away fails
five assertions; nothing short of clicking one control and then another could have
found it, which is why the script does that rather than testing each control once.

**The bar had no close button, because its background was one.** A release that began
anywhere on the panel - the frame around the boxes, which looks like decoration and is
the largest control on the bar - dismissed it. It fires on a release that was only
letting go of a selection that slipped off the end of a box, and the bar it takes away
still holds the pattern you typed. The bar now has a control that says close, in the
corner, the same height as the buttons under it, and a `Find` button on the row above
`Replace` so the search does not depend on knowing that Enter answers in that box. Esc
and Ctrl+F still work. Mutating the close box away fails one assertion; putting the
background rule back fails nineteen, because every later click in the suite then finds
no bar.

The pattern box's width was `cw - 340`: a number that left room for the Match case
square, its label and the hint, and nothing else. It is measured against those now, so a
control added to that row takes its width from the box instead of drawing over it - the
same mistake that had put Match case where no press could reach it. The hint beside them
("Enter: next / replace") is dropped at this width by its own rule that half a sentence
reads worse than none.

**A selected run belongs to the box being edited.** Pick text out in the pattern box
and Tab to the replacement: the pattern box goes on wearing its band while the keys work
next door, and a band in a box the keyboard has left reads as something still selected
that the keys on screen can no longer type over, delete or copy. The same holds for the
boxes of one dialog - click from the server box to the user box and the server box stops
showing the run. The caret and the text are untouched; Tab back finds the position, just
not the picking-out. This is scoped to a group on purpose: closing a dialog and opening
it again finds the form exactly as it was left, selection and all, which is what
stopping halfway through is supposed to look like. The clear lives in `ui_caret_tick`,
which already asks each frame whether the focused box changed - one question, already
answered, rather than a call added at every place focus can move. `findsel`, `replsel`
and `fieldsels` say which boxes are showing a run; four assertions in `repl.script` and
one in `conn.script` fail when the clear is mutated away.

**A click in the lower box stays in the lower one.** Ending a selection in a box
must not restore the focus to `UI_FOCUS_FIND` by name: the press puts the caret where
the pointer was, and if the release moved it back, a click between the two boxes would
flicker to the one clicked and return to the one left. The release hands the focus back
to whichever box the drag was in, and reverting that one line makes the assertion say
`focus is 3, expected 4`.

**The bar is laid out once.** `ui_find_geom` places both boxes, the square and the two
buttons, and the draw, the press, the release and the cursor all read its answer: nothing
places the parts again from its own offsets, and the hit test reads the box the draw
actually made rather than guessing the pattern box's width from the bar's width
(`x+60 … cw-180`) - a guess 100 px wider than the box, which would let `box.script`
point at 300 and be told it was the box. Those coordinates name
the parts the layout made, and the cursor answers for both boxes: an I-beam over either
box, an arrow over the square and both buttons. Six statistics of that geometry are
pinned, and a second mutation - the match test ignoring the case rule - fails three
assertions that the case-insensitive half of the suite cannot see at all, which is why
the suite does a `Replace all` with the square ticked.

## A batch that answers twice

`select 'a' a; select 'b' b;` is one batch and two answers. The engine always ran
both - `sql_sqlite_exec` walks the statement list with `sqlite3_prepare_v2`/`tail` -
but a tab kept one `dat_result`, so the first answer was overwritten before it was
ever drawn and the second was the only one anyone saw.

A tab now keeps them all: `set` (a heap array, one per answer the batch produced),
`nSet`, `setShown`, and `ui_set(t)` returns the one being drawn or a static empty set,
so no caller has to test for NULL. A `dat_result` is ~12.9 KB before its rows, which is
why the array is heap-allocated per tab rather than inline: a tab that ran one query
pays for one.

**The strip of tabs above the grid is absent when there is one answer.** The common
case pays no height for a feature it is not using. The strip's nodes are built once at
layout time with `visible = 0` and the frame code turns them on when `nSet > 1`: the
layout's shape therefore never changes between queries, so a batch that answered twice
and then once does not resize the results panel under the grid you are reading.

**Switching answers resets the grid's own state** - selection, sort column, dragged
column widths, scroll. All of it belonged to the previous answer, and a grid that
remembers where it was scrolled in another result set is showing a row that is not
there.

**F5 leaves the keyboard in the editor.** F5 does not move the focus to the grid: the
next keystroke would go into a grid that answers no keys. A person at F5 is in
the query; Ctrl+L and the mouse take you to the grid when you want it.

Coverage: `test/scripts/res.script` (shots 201-207 - two answers, the second one
chosen, back to the first, one answer with the strip gone again, an answer followed by
an error, the answer still there after switching back, and an error with no answer),
the stats `sets` and `setshown`, `expectlabel` for the strip's own words ("Result 1",
"Result 2") and `expectcell` for a chosen cell, and a `contrast-res` pass over the
strip's surfaces and labels.

## A batch is as long as the person who wrote it wrote it

`UI_MAX_SETS` was 8, and it was not a display limit. Every executor looped
`while (*p && nRes < maxResults)`, so the eighth answer did not merely close the row of
tabs - **it stopped the batch.** Nine `SELECT`s and an `UPDATE` was eight tabs, no
update, and a messages pane complaining about a result nobody had asked to keep. The
statement count the status bar reported was the number of tabs, which agreed with itself
and disagreed with the script.

The answers now go into a `dat_setlist` that doubles as the batch keeps answering;
`NG_SETS_FIRST` is where it starts, not where it ends. What it can still refuse is
memory, and a refusal is said out loud: `stopped` is set, and the messages pane prints
"The batch stopped early: this program could not hold any more answers from it." The
call sites that can only ever have one answer - the explorer's catalog queries - say so
in their type: `dat_sets_one()`, a fixed slot over a record the caller owns, and
`dat_sets_answer()` finds the answer in a batch that puts records in front of it.

**The row of tabs is a node budget, and the kept answers are the same budget.** A tab is
a node, nodes are built once at startup, and `UI_SET_TABS` (32) is how many the row has.
Answers past that are counted and announced - "This batch answered 33 result sets; the
answer row keeps the first 32" - and *not kept*, rather than held in memory that nothing
on screen can name. An answer with no tab is an answer nobody can ask for.

**That sentence is not red.** The messages pane's kinds decide whether the status bar
says "the batch also reported an error", and a batch that answered more than the row can
show did not report an error: its statements all ran. Two ways an answer goes unkept -
the row ran out of tabs, or this program ran out of memory - and only the second is an
error. `res.script` pins the status bar's exact words so the two cannot collapse back
into each other.

**32 tabs filled the child list exactly, so the child list is now 64.** `kidsMax` was 17
and `VM_MAX_CHILD` was 32; a cap the tree fits with no room left is a cap that turns the
next feature's node into a dropped subtree. The pinned numbers are the budget: 221 of 512
nodes, 32 of 64 child slots in the widest node.

**A row that does not fit is refused, not written past the end of the array.**
`dat_result_add_row` doubles the cell array but stops growing at
`NG_MAX_RESULT_ROWS` (100 000). With a row limit above the cap - which is what a
paged window or a second knob on the Connect form gives you - `nrows == capacity`,
`newCap == capacity`, and the next row would go one row past the allocation.
`add_row` answers whether the row fit, and the executors say "there was more" instead
of drawing a row that was never stored.
`test/test_rows.c` is compiled with `-DNG_MAX_RESULT_ROWS=100` so the wall is 100 rows
away rather than a quarter of a million inserts away; take the refusal out and that suite
dies with `realloc(): invalid next size`.

**The TDS catalog writes through a list, not past a struct.**
`sql_tds_exec(db, q, &res, 2)` for a `USE [x]; SELECT ...` batch asks for two slots;
writing a second record past one record's address would overwrite whatever follows the
struct. The catalog sites use a
list, and `dat_sets_answer()` picks the record that actually answered - because an index
into a batch is a guess about a batch someone else wrote.

### What the grid's shape costs

The grid holds the rows it fetched - one `malloc`'d string per cell - so the cost of
*opening* an answer used to be the cost of the whole answer. That price was printed once,
by a one-off benchmark since removed: the shipped 100 000 wide rows were 114 MB and 2.1
million allocations *per answer*, and eight such answers was the old set cap. A page of a
thousand rows is two milliseconds however big the table behind it is - that is the number
the paging below is built on. Peak RSS in that run was SQLite's own page cache for a
two-million-row table, not the grid.

Coverage: `test/test_db.c` (a batch of eleven statements answers eleven, ten of them row
sets, and the row inserted past the old wall comes back; a list of forty answers is forty
answers), `test/test_rows.c` (the refusal, at a cap of 100), and `res.script` shots
208-210 - a 21-answer batch scrolled to its last tab with the row it proves, and a
33-answer batch whose messages pane says where the row stops.

## A window onto the answer, and the answer behind it

The grid draws thirty rows. Until now the engine handed over a hundred thousand. Nobody
had decided that: `dat_db_exec` stepped the statement to the end (or to
`NG_MAX_RESULT_ROWS`) and kept a string per cell, so *opening* a million-row table cost
the million rows before the first one was drawn. The table above is that cost, and the
window is what the program does instead.

SQLite takes a SELECT anywhere a table name does, so an answer is wrapped and given a
window:

```
SELECT * FROM ( <the statement, exactly as written> ) LIMIT 1000 OFFSET 0
```

What will not wrap - a `PRAGMA`, an `INSERT ... RETURNING`, anything that is not a plain
row set - is not something that can be paged either, and **the engine's refusal to
prepare the wrapper is what says so**. A parser of my own holding an opinion about which
statements are selectable would be a second opinion the engine is free to disagree with.
A statement that will not wrap is fetched to the row limit and says "truncated at the row
limit", which is what it always said.

**Two numbers, not one.** How many rows the answer has and how many rows this
process happens to be holding are different questions, and merging them makes the
sentences wrong: a grid showing a thousand rows of a five-thousand-row query would
say "1000 rows", which understates the query by four thousand. `pageTotal` is the answer,
`nrows` is the window, `pageFirst` is where the window sits. `ui_rows_said` is the one
function that turns them into the number a sentence quotes, and it is quoted by the status
bar (`5000 rows`) and by the Messages tab (`(5000 rows returned)`) - never by the window's
size.

**The scroll bar spans what is held, not what exists, and that is a bargain rather than
an accident.** When the scroll reaches the last row in hand, `ui_grid_stream` asks for one
more window and appends it below (`dat_db_more`); the thumb grows as the answer grows
beneath the fold. The alternative - a thumb that spans all two million rows - would need
a page fetched for every position a dragged thumb passes through, which is a query per
pixel. Saying the answer's size in words, beside the bar, is how the difference gets
told: `5000 rows` in the status bar is the answer, and the rows arrive as you reach for
them. Appending rather than sliding also keeps every row number the grid has printed true
while the answer grows; a sliding window renumbers the rows on screen and sends the chosen
cell into space.

One page per reach of the bottom, one page per frame at most, and a refusal takes the
answer off the pageable list: an answer whose tables have been dropped underneath it is
not going to come back, and asking again every frame is a query per frame, which is the
shape of a bug that looks like a frozen window.

**Ordering is asked of the engine.** Clicking a column header on a windowed answer calls
`ORDER BY <n>` on the wrapper and starts the window again at the top, because sorting the
rows in hand would sort a page and put an arrow in the header that describes the whole
answer - the row twelve pages down would stay twelve pages down, and the arrow would be
lying about it. When the engine refuses (the objects are gone, the shape will not take an
ORDER BY), sorting what is held is the honest fallback: it is what the program has. The
cost is in the table above: an unindexed column costs 152 ms per ordered page, because the
sort is done again.

What this costs, named: two windows of one answer are two runs of it, so an answer that is
not stable - concurrent writes, a call to a non-deterministic function - can show a row
twice or hide it. The count in the status bar is a snapshot of the moment the answer was
first asked, and it is a count of rows rather than a promise about them. Paging is a
SQLite-backend feature today; TDS answers whole, and its
answer carries the row-limit sentence as before (`rowsTotal 0` in the pinned statistics is
it saying it has no window to hold).

Coverage: `test_db.c`'s `test_page` (a window over 5 000 rows; the window's own bounds;
the answer's size asked once and kept; an appended window starting where it was asked to;
an ordered window whose 1000th row is the answer's 1000th, not a re-sorted page; a `PRAGMA`
refusing to be paged; and after `DROP TABLE`, the page still in hand - *an old page beats
an empty grid*), and `test/scripts/page.script`, whose state assertions are the ones the
feature turns on:

```
expect nRows 1000        # held
expect rowsTotal 5000    # answered
expect pageFirst 0
expectcell 1999 1 2000   # after one drag to the bottom: the window moved
expect gsatmax 1         # at the end of a 5000-row answer, and nothing more fetched
```

plus shots 220-224: the window over the answer, the end of the answer, an ordered window
ascending and descending, and the Messages tab quoting 5000 rather than 1000. `rowsTotal`
and `pageFirst` are in the pinned statistics.

## The scroll bars and the last row of the grid

The row bar is not laid over the bottom of the row area: a bar handed
`by + bh - UI_BAR_W` with `bh` the whole pane under the header would have its
quarter-black track over whatever is underneath, so the last row of the answer
would show through it with the thumb sliding across the middle of someone's column,
and the row could not be scrolled clear because the scroll range would be computed
from the same `bh` the bar was sitting on.

One bar's width comes off the rows, taken in `ui_grid_geom()` rather
than at the point of drawing, so everything that asks that function is handed the
same body: the row loop's last row, the column bar's track, the clamp's `gridMaxY`,
and the paging code's question "is the bottom row in view". The row bar itself is
drawn flush with the bottom edge of the pane whether or not it is wanted; whether it
is wanted is a question about the columns - their measured widths against the pane -
which is decidable before anything is drawn. That is what lets the geometry reserve
the band without asking the bar's own `on` flag what it decided last frame.

The column bar's track and viewport are one number: a track of `bh - UI_BAR_W`
against a viewport of `bh` carves the corner out of the track but not out of the
fraction, and the thumb would be drawn a bar's width longer than the area it stands
for. Track and viewport are one number, and there is no second `ui_bar_calc` call
patching the corner.

`rowBarOverlap` is the stat: how many pixels of row the bar's band covers, read from
the box the painter recorded for the row area and the box the bar drawing recorded
for itself, rather than from the layout formula, which would agree with itself.
`grid.script` wants it at rest and after a drag that runs past the end of the track,
and it reports 8 when the reservation is taken back out:

```
expect gridHBar 1
expect rowBarOverlap 0      # the band belongs to the bar
bargrab gridBar
barhold gridBar 400
expect gsatmax 1
expect rowBarOverlap 0      # at the end of the answer as well
expectcell 39 10 column-40-juliett
```

Twelve shots moved, and all twelve moved at the bottom of the grid's
pane: the bounding box of each difference is y 637..775, x 286..1279 at 1280x800 and
y 475..535, x 590..759 at 760x560. Nothing is recorded for the bar in the contrast
passes, and that is the tool speaking rather than being skipped - a translucent veil
over a row is not two surfaces with a legibility question between them.

**The editor's row bar had the same defect, and now has the same treatment.** It was
placed the same way - `self->y + self->ch - UI_BAR_W` over the text, with its viewport
the whole node - so the bottom line of a script sat under a translucent track with the
thumb sliding through it, and the thumb was again a bar's width longer than the area it
stood for. The editor records its own band (`edBodyY`, `edBodyH`) at the point it draws,
and the band is what the text is drawn into, what the vertical bar runs along, what the
minimap's height is, and what the editor's own `viewH` becomes - which is the single
lever, because the scroll range, the caret kept on screen and the minimap's viewport all
ask `viewH`. Whether the band is taken comes off the same decision the grid's comes off:
a line wider than the text column, measured before anything is drawn, so the geometry
never asks the bar's `on` flag what it decided last frame. `edBarOverlap` is the stat,
read the same two recorded boxes apart, and `session.script` wants it at rest and in the
middle of a horizontal drag. The two editor-bar shots,
the gutter-edge handle shot taken in the same window, and two shots of a document
scrolled so that its last line sits in the band are the pictures of the band. The band
costs nothing on Linux (994,440 B
stripped, unchanged) and 512 B on Windows (1,693,184 → 1,693,696).

## One answer says its size once

A query's row count is said once, in the left cell of the status bar.
A number said four times is a number nobody reads, and a strip inside the grid
costs 18 px of rows plus a second frame line that read as one more pane edge.

One function, `ui_answer_sentence`, writes that sentence, and one place says it:
the left cell of the status bar. It is the same words whether you arrived by F5 or by
clicking a result tab (`1000 rows`, `Result 2 of 2 - 1000 rows`, `No results
returned`). The truncation note rides inside it: a warning that lives on a strip
nobody takes away is a warning nobody gets. (The engine also says it in Messages,
and still does.)

The elapsed time follows the same rule: the left cell does not open with
"Query finished in 73 ms" while the right cell of the *same bar* says "SQLQuery1 -
executed in 73 ms". The left half is about the answer, the right half about the
run.

**Removing a node moves its neighbours.** The tab row is an H stack: if the two tab
buttons were sized `VM_UNIT_PCT` with `w = 0`, the layout reads that as "a share",
and three relative children - Results, Messages, and the count - split the row into
equals. Delete the count and the two tabs each grow by a third, sliding
"Messages (1)" 130 px to the right in every screenshot at once. The buttons are
content-sized (`ui_btn_w`: padding + icon + gap + the widest label the tab can
ever say, `Messages (128)` because `UI_MAX_MSGS` is 128). That is also what stops a
tab from ducking sideways when a message count gains a digit.

**A chosen cell keeps its word.** A click on a cell must not blank it: the cell's
own shade is painted in the row loop, under the text. A fill painted in the block at
the end of the grid painter that draws cell borders would go down *after* the
glyphs, and only the last-painted rectangle erases; the row band, painted before
the text, is why the rest of the row survives. The border stays last, since
a border has no interior to hide anything behind.

**A failed batch puts its sentence where it is read.** `bottomTab` is not
"Results, if any table came back": for a batch that answered and then broke, that
would mean rows on screen and the apology unread one tab away - a query that fails
silently. `failed` decides: an error brings Messages forward, and the rows stay
on the other tab, one click (or Ctrl+L) away. `action SHOW_RESULTS` in `res.script`
proves the answer survived the switch: its shot is the cheapest proof available
that switching back finds exactly what was there.

`test/scripts/grid.script` clicks a cell,
and states where it clicked in terms of the layout it measured: 200 px in /
60 px down is the second row of the word column, `selRow 1 / selCol 2` is what the
click answers with, `expectcell 1 2 two` is the value that lives there. A click past
the last column selects nothing (an
empty part of a row points at no value), and a second click moves the choice. `selRow`,
`selCol` and `bottomTab` are assertable states, because a click and a
pane choice are each invisible in a hash on their own.

## A picker is asked in the language of files

In the Connect dialog's SQLite half, the Browse button opens the picker with the
box's contents translated. The box opens
holding `:memory:` - `dat_conninfo_default` puts it there, and it is a real answer:
SQLite opens a database with that name. It is also **not a path**, and handing the
box's contents straight to the system picker as its starting name would be wrong:
Windows reads a leading colon as the start of an alternate-data-stream name, so the
dialog reports a path error or never appears - and a control that opens nothing is
indistinguishable from a control that does not work.

Two functions in `dat_db.h`, next to `dat_conn_title` (both translate a connection's
name into something a person or a shell can act on):

* `dat_conn_is_file(name)` - a path, or not: `:memory:` and `:temp:` (leading colon),
  `file:x.db?mode=ro` (a URI), and anything with `?`, `*` or `"` in it are not.
* `dat_conn_seed(name, out, n)` - the name when it is a file, an empty string when it
  is not, and never half a name: a seed that does not fit is dropped rather than
  truncated, because a picker opened in the wrong folder is an annoyance while a
  partial path silently names a different database.

The name in the box is what the answer *replaces*; it is not where the search starts.
The button stays live with `:memory:` in the box, and a picked path overwrites the URI -
which is what `conn.script` already exercised through `picked`, and what it also
asserts about the question: `expectseed <empty>` after a Browse click on
`:memory:`, `expectseed conndb/seven.db` after one on a real file. `a->pickSeed` is the
seam - the system dialog cannot be screenshotted, but the question the app put to it
can be pinned.

Coverage: 15 unit cases in `test_db.c` (the names SQLite accepts and a person types,
in both path dialects), and the two `expectseed` assertions in `conn.script`. Zero
screenshot changes: this renders nothing, which is why it needs a state assertion
rather than a picture.

## The top of the tree names the place you are connected to

The object tree's root is written by one function, `dat_conn_title`, which the Connect
dialog, the desktop's startup and the harness's `connect` command all call - three
hand-written titles are three chances to say something different about one connection:

| what the connection is | what the root says |
|---|---|
| SQLite, no file | `SQLite (memory)` |
| SQLite on a file | `SQLite (orders.sql)` |
| server, address as typed | `SQL Server (ACME\SQLEXPRESS)` |
| server and a named database | `SQL Server (ACME, Orders)` |
| nothing | `Not connected` |

The word before the bracket is the dialect, so the label also says what the editor
expects to be typed into it. Inside the bracket is the half a person uses to tell their
own connections apart: a file gets its name, not its path (the path is what the Connect
dialog shows and what the tab is named after, and the panel is 300-odd pixels wide), and
a server gets the database as well when the connection named one, because two roots on
one instance would otherwise be the same words. `NG_NAME_MAX` is not generous: the
name is what gets shortened, never the brackets, because a label cut by `snprintf` ends
`SQLite (orders.sq` and a reader cannot tell a clipped name from a database whose name
really does end there.

`expectroot <text>` pins the words in the scripts: it is the one place that answers
"which connection am I looking at" without being asked, and it is not a layout node -
the tree is drawn from the object list - so no `expectlabel` can reach it. Eleven unit
cases cover the shapes above plus truncation.

Not done: the toolbar's right-hand end, which should say which server the tab in front
of you is talking to, and several connections at once. Both will call the same function.

## A SQLite tree, opened

A SQLite connection's tree opens to its branches: the connection
opens, the row is there, and pulling a branch open answers - every catalog query
reaching the tree, not an empty answer three times in a row for Tables, Views and
Programmability.

The queries are not the whole story. `ui_conn_rec_ci` - the function that turns a saved
connection record into the `dat_conninfo` the database layer wants - starts from
`dat_conninfo_default` and overrides the fields a record does carry; the defaults own
the fields a file says nothing about. A struct zeroed and filled only with the fields a
record has would leave `rowsLimit` - a field of that struct a saved record says nothing
about - at zero, and zero is not "no limit": it is a window of zero rows. Every catalog
query would run, answer, and have its rows discarded by the fetch before the tree ever
saw them.

What the tree shows for a file, once it expands:

```
  SQLite (tree.db)              the connection, named by dat_conn_title
    main                        PRAGMA database_list: main, temp, and any ATTACH
      Tables
        t1
          Columns               pragma_table_info
          Indexes               CREATE INDEX        (origin `c`)
          Keys                  PRIMARY KEY, UNIQUE (origin `pk`, `u`)
      Views
        v1
      Programmability
        Triggers                sqlite_master type='trigger', note "on <table>"
```

Four things that were decided rather than inherited:

* **A view lives under Views.** The query asks for `type IN ('table','view')` and
  files each row under the folder its kind names: a row that lands in the Tables
  folder and is relabelled afterwards leaves a Views folder *marked loaded with
  nothing in it*. A folder that claims to have been read and holds nothing is the
  tree lying about having looked.
* **No Stored Procedures, no Functions.** SQL Server's form carries them because SQL
  Server stores procedures and functions inside the database. SQLite has no place to
  put one - a function exists only in a client that registers it - so those two
  folders would be folders that can never hold a thing however often they are opened.
  Triggers are the one programmable object SQLite really keeps, so Triggers is the one
  folder it gets. `treeRows` pins that: the tree is asked to hold eight rows and holds
  eight, and two more folders would make it ten.
* **Keys and Indexes are different folders, and pragma_index_list says which is which**
  through its `origin` column: `pk` and `u` are constraints and go under Keys, `c` is a
  `CREATE INDEX` and goes under Indexes. The fourth origin, `a`, is an automatic index
  the planner built for one statement and threw away afterwards; it is not part of the
  schema, so it is not listed at all.
* **A table row does not say "table".** The row is standing
  in a folder called Tables; a note beside it would be the same word twice, and it
  would take 29 px of a 280 px pane from the name.

`sql_sqlite_expand` runs two queries
in a row through the same `dat_setlist`, armed with `dat_sets_one`. That list is
*fixed* - one slot, no growing - so the list is re-armed between the two queries:
with the first query still holding the slot, `dat_sets_next` reports the list full and
the second query's answer is dropped with no error anywhere. `expectname detail 8
UNIQUE` is what keeps the re-arm in place.

`test/scripts/sqltree.script` (shots 310-313) drives all of this through the editor -
`CREATE TABLE`, `CREATE VIEW`, `CREATE TRIGGER`, `CREATE INDEX` typed and executed -
so the catalog is read from a database the program made rather than one the test wrote
behind its back. Four mutants prove the assertions discriminate: zeroing the conninfo
again, routing views into Tables, dropping the trigger query, and putting the
Stored Procedures and Functions folders back each fail with the row they are about.

## A name picked up out of the explorer and let go in the query

A press on a row in the object explorer, a move, a release inside the query: the name the
tree was showing appears at the point where the pointer let go, with the caret after it.
What can be picked up is what the tree draws with a name of its own - tables, views,
columns, keys, indexes, constraints, triggers, procedures, functions, types - and none of
the folders that hold them. `Columns` written into a query is not an answer to anything,
and the top row's words ("SQLite (memory)") are a sentence about a connection rather than
an identifier anybody can type.

**The name is the one the program already writes.** The feature list asked whether a
column under a table is called `Person.BusinessEntityID` or `[Person].[BusinessEntityID]`.
That question was answered years ago, by the "Script Table as" items: `dat_script_target`
decides the qualification for a dialect and `dat_quote_ident` decides the quoting. The
drop calls those two and adds nothing, so the name left in the query and the generated
statement about the same object cannot disagree - a column names its owner first, which is
one level deeper and the same two rules. On a SQLite connection that is
`"Person"."BusinessEntityID"`; on SQL Server the same code writes `[Person].[...]`.

**The demo's tables carried a schema they do not have.** The rows are borrowed from a SQL
Server sample database in which everything does live under `dbo`, and the demo catalog said
`dbo` too. But `schema` is not a label: it is the field `dat_script_target` quotes into
every statement the explorer generates, and now into every name a drag leaves in the query.
The demo's engine has no schemas and its tree draws no schema level, so the app was naming
a level this connection does not have - `SELECT * FROM "dbo"."Person"` against an engine
where that fails. The field is empty now, the statements say `Person`, and a check in
`test_db.c` fails if a `dbo` is put back. Six screenshots and four unit assertions moved,
which is what a fix that reaches the generated text is supposed to cost.

**One question about the chevron, asked twice.** The arrow that opens a node and the name
that opens a query share a row. `ui_tree_chevron` answers where the arrow is, the press
asks it before starting a carry and the release asks it before scripting a SELECT. Two
copies of "where the arrow is" is how a press begins a carry over the very pixel that means
"open this instead", and the extraction is what made the demo's folder arrows work with a
button held down.

**The name is copied when the button goes down, and never carried as a pointer.** A
Refresh, a reconnect, a database written out to a file: any of them throws the tree away
while the button is still down, and the row the press went down on goes with it. The carry
holds the qualified name and the icon kind, both copied at the press, and `ui_tree_free`
clears the carry - not because anything was about to dereference freed memory, but because
a chip still hanging over the window after its row is gone is a picture of an object that
no longer exists. `drag.script` carries a name into the air, runs `REFRESH` under it, and
lets go over the query: the tree is rebuilt, the carry is gone, the document is what it was.

**Letting go is a caret and an insertion**, not a special edit path: the release point goes
through `sqlo_ed_click`, the name through `sqlo_ed_insert`. The undo journal, the syntax
colouring and the scroll-that-keeps-the-caret-visible already know what to do with those, and
the drop opens its own undo group so `Ctrl+Z` takes the name away and leaves whatever was
being typed in the other pane alone. Letting go somewhere that is not the query does nothing
at all, which is what letting go in the wrong place has always meant.

**One function decides where it lands**, and three things ask it: the chip's frame, the
pointer's shape, the release. `ui_carry_target` says the editor's text and nothing else -
the grid, the messages pane, the tab strip. The gutter counts as the text, because a drop
lands on the line the pointer is level with. The minimap does not: it sits inside the
editor's rectangle, and dropping a name on a picture of the file is dropping it on a map.
That is a distinction the hit test cannot make by itself, so the strip's own rectangle is
subtracted from the target.

**The chip is framed and it is drawn last.** Words painted straight onto three panes read
as a rendering fault - the lesson the context-menu arrows already taught - so the name
travels in a bordered box with the object's own icon, over the context menu, the completion
list and the scroll bars. Its border is the accent colour over the one place it can land and
the ordinary panel border everywhere else, and the icon and text dim when it will not land,
so "will this do something" is answered before the button comes up rather than after. The
pointer takes the same side: I-beam over the query, arrow everywhere else, checked ahead of
the scroll bars so a carry crossing a bar does not pick up that bar's cursor halfway across
the window.

**Four pixels, and Escape puts the name back.** `SQLO_CARRY_START_PX` is how far the pointer
has to travel before a press on a name is a carry: a click that wobbles has to keep its
SELECT, and a drag that means to travel moves further than a wobble does. Escape with the
button still down cancels, and the cancellation is remembered as a third state rather than
as "no movement" - so the release neither drops nor falls back into the click that scripts
a SELECT for the row the name was picked off. `drag.script` ends a cancelled carry back on
its own row and asserts the document still holds one character.

**A carry is named by row number, and row 0 is the top of the tree.** `ui_init`
zeroes the app struct and then lists the drag state's "none" values, because for most of
them none is -1. `dragRow` was not on that list, so every desktop run held row 0 in the air
from the first pixel the pointer crossed - and the move handler that swallows a carry sits
*ahead of* the splitter's in the chain, so no drag in the window worked at all. The x11
splitter test caught it (`C click+drag` came back byte-identical to `A hover`). The headless
scripts could not: every scripted press is preceded by a move that belongs to the same
interaction, and every press clears the state. A "none" that is not zero has to be listed
where the others are listed, which is now one call to `ui_carry_clear` rather than another
field in a list.

**What the eight shots and the five statistics do not reach.** `drag.script` pins
`carryOn`, `carryKind`, `dropIn`, `carryFits` and the document's length, and the run walks a
table, a column, three wrong places to let go in, Escape twice, and a tree thrown away
mid-air. What only a person with a SQL Server will see is the three-part qualified name
(`[HumanResources].[EmailAddress].[BusinessEntityID]`) and the procedures: the test database
has no schemas to qualify through and no procedures to pick up, so the depth of the
qualification is asserted on a column under a table and nothing deeper.


## The word that cuts a batch

`GO` separates batches: a script with it in it is sent more than once, and each part
is its own round trip. That is the whole point of a batch separator - a `CREATE PROCEDURE`
and the `EXEC` that follows it cannot be one send, because the procedure does not exist
until the first send has been answered - and this console makes one.

**The split is a scan the executor drives**, one separator at a time, so there is no cap
on how many a script holds and no array to size.

**The scan is lexical, and it is one rule for both backends.** A `GO` inside a string
literal that spans lines is letters, and one inside a block comment that spans lines is
a comment; `GO 3` is a count. GO is an instruction to the tool that reads the script, not
to the engine, and this program is that tool - so the rule is one rule, both backends.

**The rule, stated exactly.** The word GO must have nothing but whitespace before it on its
line, and after it only whitespace, at most one positive integer from 1 to 1000, and
whitespace or comments to the end of the line. Anything else on the line - `GO SELECT 2;` -
makes the line text rather than a separator, and the engine is the one that says what it
makes of it: the messages pane prints `near "GO": syntax error` for that, on the line that
asked. The scan is lexical: only the tokenizer knows that
a `GO` inside `'a\nGO\nb'` is letters, and the value in the grid says so.

**The count belongs to the batch that just ended.** `SELECT 1; GO 3` sends what came before
three times - which is what `GO 3` means in the tool this console is modelled on, and three
answers is what the messages pane prints. A count the program will not honour (`GO 0`,
`GO 99999`) is refused in its own record, on the line that asked: *"GO must be followed by a
positive integer from 1 to 1000; the batch was sent once."* Rounding would be the program
agreeing to something it was not asked to.

**The boundary is also where an error stops.** Each backend stops its own batch on an error
it cannot go on from; the next batch is still sent. A script cut into sends was written to
be answered in pieces, and a failure in the middle of one piece is not a reason to skip the
next. `go.script` runs three batches, one of which asks for a table that is not there, and
asserts two answers, one error, and the order they arrived in.

**Three line numbers, and which one goes where.** An engine numbers lines from the start of
what it was given, and that is right: it is what a real server does, and the messages pane
prints those numbers. But the gutter mark and the click-on-a-message jump have to be a line
of the script, so every record carries the script's line, and `sql_batch_lines()` adds each
batch's place in the script once per batch. For a backend that names the line only inside
the words of its message - TDS does - the number is read back out of that text. The run
in `go.script` shows both numbers disagreeing on purpose: the message says
`Line 1` of the batch it was sent, and the gutter marks line 3 of the script.

**SQLite was putting a byte offset in that field.** `r->errLine = p - sql` is where the
statement started in bytes, and the UI added it to a line count. A bad statement ten bytes
into a three-line script marked line 9 of 3; and for the single-line scripts the suite is
full of, the mark landed past the end of the document, so the app painted no error line at
all - the defect hid itself. It counts lines now, and where the engine names the token it
tripped on (`sqlite3_error_offset`, which SQLite 3.38 and later do) the mark moves to that
token's line rather than to the statement's.

**The word is drawn as the word that does something.** A separator line is painted in the
keyword colour, and `go` used as a name is not - a control coloured like data reads as data.
The colouring does not have its own rule about the word: it asks the scan the executor splits
with for the spans, and colours those. The first version asked its own question - "is this GO
the first thing on its line" - and so painted `GO SELECT 2;` as a control in the editor while
the executor was treating exactly those characters as text. That is the same bug this project
has kept elsewhere (a hover rectangle computed independently of the click that acts), and the
check that caught it is a unit check on the run kinds, not a screenshot: at 11 px with
sub-pixel glyph rendering, the colour of a two-letter word is not something pixels can be
asked about, and the contrast tool says so. Six screenshots in the minimap script moved when
the colouring went in, for a reason worth recording: the harness's own document generator
writes a `GO` line every eighth shape, because a picture of a real script has them in it.

**What is still not reached.** No server is driven by the suite, so the TDS path - the
backend whose line number arrives inside its message text - is asserted on a synthetic
record rather than on a wire. And the batch boundary's real value, a `CREATE PROCEDURE`
followed by the `EXEC` that needs it, needs a server to be seen.


## Statements that end at a line break

`GO` says where a *send* ends. This is about the other end: the one inside a send, where a
person writes four queries one under the other and never types a semicolon. Those are four
statements, and the console reads them as four: a send that held them as one would be, for
SQLite, a parse that stops at the second statement and answers only the first, and for the
demo engine one lookup against the whole batch with the rest quietly dropped.

**The reading is inference, and it is allowed only where it is sure.** `dat_sql_infer_semi`
walks the same token stream the batch separator uses and puts a `;` at the end of the line
*before* a word that can only begin a statement. The word list is deliberately small, and the
reason is that a wrong insertion cuts a correct statement in half, which is worse than the
missing terminator it was trying to fix. `SELECT`, `INSERT`, `UPDATE`, `DELETE`, `DROP`,
`CREATE`, `ALTER`, `TRUNCATE`, `GRANT` are on it. `SET`, `WITH`, `BEGIN`, `IF`, `ELSE`,
`WHILE`, `UNION`, `FROM`, `AND` are not, because they continue a statement as often as they
start one: `UPDATE t` newline `SET x = 1` is one statement, and `SELECT * FROM orders`
newline `WITH (NOLOCK)` is one statement.

**The guards are the rest of the care.** A break inside brackets never splits, so a CTE body
or an `IN (...)` list spanning lines stays whole. `BEGIN ... END` compounds are tracked - and
`BEGIN TRAN` / `BEGIN TRANSACTION` are counted as a transaction rather than a compound, the
same distinction `dat_sql_folds` already makes for folding. A statement that *owes* something
is not cut while it owes it: an `INSERT` waits for its query body, a `WITH` for its outer
`SELECT`, an `IF`/`WHILE`/`ELSE` for the statement it controls. `VALUES` satisfies an INSERT
because `INSERT INTO t (a) VALUES (1)` newline `SELECT * FROM t` is two statements and much
the commoner shape; only a `SELECT` satisfies the query-body form. A `WITH` after `FROM` is a
table hint, so only the `WITH` that leads a statement counts as a CTE.

**Inference is silent.** No message, no gutter mark, no colour says a terminator was put in.
A semicolon the person did not type belongs to the reading of the script, not to its text -
and the assertion `expect docLen 165` in `stmt.script` is there to keep it that way: the
document on screen after the four lines have been executed still holds exactly the 165 bytes
that were typed. If a script still does not parse after all this, the engine's own error
appears on the line it fell on, and the person fixes the script. That is the boundary of the
feature: the console reads what a person plainly meant, and does not rewrite what they wrote.

**A typed `;` ends the statement before it, it does not begin the one after.**
The reset happens after the semicolon is counted: if a typed `;` were counted as the
first token of the statement *after* it, that statement would already have
"started" before its own first word was read - the `INSERT` in `... ;\nINSERT INTO t\nSELECT
1` would never get marked as owing a query body, and the console would send
`INSERT INTO t;` and report `near ";": syntax error`, an error its own insertion had
written. The unit cases that pin this all name a
statement that follows a typed semicolon.

**The demo engine answers a batch one statement at a time.** It is a canned lookup - it finds
a table name in the text and returns that table - and it steps the statements:
two statements joined by a `;` each get their own answer, which is also what makes the
console's reading of statement ends visible in the screenshots: both answers arrive,
each with its own tab in the answer row, and an unrecognised statement gets its own
"Invalid object name" error with the line it is on. The messages pane holds one row
per statement, so the row the error-jump test clicks is row 1 rather than row 0.

**The console opens with an empty first tab.** The first tab holds nothing - a script
the person did not write, in a window that was supposed to be theirs, would be the
wrong thing to open with. The statement-splitting reading is covered by
`test/scripts/stmt.script`, which types the same four lines through the ordinary `text`
door and executes them: four records in the messages pane, and a grid holding the row
the third line asked for.

## A fill-in prompt is one word, so one double-click takes it

The explorer's templates leave blanks: the console does not know the value that belongs in the
row, and inventing one would be a guess wearing the face of an answer. What was ours to choose
was the spelling. SSMS's, `<PersonId,int,>`, does something
annoying in an editor: the brackets sit *around* the word rather than being part of it, so a
double-click in the middle selects `PersonId` and leaves the comma, the type and both brackets
exactly where they were - four characters of punctuation for the person to notice and delete
by hand. A prompt here is `_PersonId_int_`. `_` is a word character by this editor's rule
(`ng_word_is`, the one rule shared by the query and every text box), so the whole prompt is
one selection and one paste over it. `tmpl.script` proves it on pixels' behalf by clicking
twice inside a prompt and asserting `selLen 7`: the seven bytes of `_table_`, both underscores
included.

**That is also why a bracketed type is spelled without brackets.** `nvarchar(50)` arrives from
the server that way, and a bracket inside a prompt stops a double-click dead in front of it -
the selection would take `_nvarchar` and leave `_50)_,` behind. The type's punctuation becomes
one underscore instead of being dropped, so the prompt reads `_FirstName_nvarchar_50_` and
still says what the column is. Consecutive underscores collapse: `_nvarchar__50_` is the same
word with a gap the eye reads as a break.

**The Tables folder offers the shapes, with the table's name blank too.** A table node knows
its columns, so the menu over a table can write a statement about it. The folder knows nothing
to write about, and so offers `CREATE TABLE`, `UPDATE` and `DROP TABLE` with every name in
them - the table's own included - left as a prompt. Those names are deliberately *not*
quoted: `dat_quote_ident` would wrap them the way this connection wraps a name (`[table]`,
`"table"`), which puts a bracket back around the word and is the exact thing the underscore
spelling was chosen to stop; and quoting a prompt would claim the console had already chosen a
name. `DROP TABLE` is offered from the one node that names nothing precisely because it
destroys something the moment it is run: the statement cannot mean anything until the person
types which table, and the typing is the confirmation.

**What is still not reached.** There is no `ALTER TABLE` shape, the folder templates are not
schema-qualified (a folder has no schema either), and nothing walks the person through the
blanks - no tab stop between prompts, no "3 of 5 filled in". The inference never splits
anything it is unsure about, and never says what it inferred: a person who wants their script
punctuated has to punctuate it.

## An assertion that checks the document

`mm.script` has a line that says the point of the minimap is not to move the caret:

```
expect caretByte 13796
```

The assertion is real: `caretByte` is a name the
harness knows, so the run prints its value and the Makefile selects on `^FAIL`
*and* asks the exit status of the run. A stat the harness does not know prints
`unknown state 'caretByte'` and sets its failure flag - a complaint that does not
carry `FAIL` is chatter, and an exit status that is never asked is how an assertion
can quietly assert nothing. The claim it pins - a press in the strip is not a press
in the text - and the shot above it, a strip that has not jumped, are both checked.

Three things keep a broken assertion from hiding:

* `stat_value` knows `caretByte`, so the byte offset of the caret is assertable
  instead of only printable in the `dump` JSON. A line and a column are a weak way to
  claim the caret did not move; the offset is the claim.
* Every line the script parser prints about a script problem now starts with `FAIL`:
  unknown command, unknown state, unknown statistic, no node named, a click aimed at
  a dialog that has not been laid out. Selecting on the prefix is how the harness's
  output is read; a complaint that does not carry it is chatter.
* The Makefile asks the run's **exit status**, not only its output, and says which
  script died and how many screenshots it drew before it did.

The claim itself is pinned. The expected number is not copied off a run:

```
expect docLen 10305     # what `fill 300` made
expect caretByte 10305  # the caret is where the fill left it
```

and the same 10305 is asserted again after the press in the strip. Two numbers that
come from the program, whose equality is the point.

## A caret on the wall clock

The x11 suite types eleven `a` into a text box one way (eleven taps) and another
(a press plus ten auto-repeat pairs) and demands the two pictures be identical, which
is what "the held key reaches the text box" means when you cannot see the document.
On a loaded machine the two pictures can differ, and the difference is not a missing letter:

```
bbox (90, 10, 92, 24)   # two pixels wide, the height of a line
```

a caret. One run's screenshot can catch it lit, the other out. The caret holds
solid for 600 ms after anything moves it, and `settle` - the loop that waits for the
picture to stop changing - can take longer than that on a busy machine; the shot
itself is taken when the app's frame budget runs out, so the blink phase is a property
of the load rather than of the program. Waiting harder cannot fix a picture that is
correct at the moment it is taken and wrong a second later.

`SQLO_CARET_SOLID=1` takes the blink out of the clock for the desktop binary: the caret
stays lit. The x11 script sets it, and the `plain Left 1 / plain Right 1` step does not
restart the hold before the grab - that would race the clock, and the sequence
differs between the two runs only in how the characters arrived, which is what the
case is about. The blink is not untested: it is measured where a clock can be pinned,
in the headless harness, which counts frames and sweeps `caretOn` across them.

Five x11 runs under twelve burning processes, 5/5.

## The caret in the query

The hold is `NG_CARET_HOLD_MS`, and `sqlo_ed_hold_caret`
uses that constant rather than a second copy of `600.0`. The caret in a query stops
blinking while the hand is typing it - a caret which stops blinking stops saying
`the keyboard is here` - and the boxes hold the same way: `ui_caret_tick` diffs
their state per frame.

Both carets are observable: the harness reports the boxes' blink as `caretOn` and
the document's as `edCaretOn` - a stat exists only for what someone thought to
expose. And `SQLO_CARET_SOLID`, the switch the x11 suite sets so a grabbed region
stops changing, is tested in the box rule *and* the editor's: a caret that kept
blinking under it would make the baseline record whichever half-period each run
happened to reach.

The rule is one function, `sqlo_caret_on(nowMs, holdUntil, solid)`, and the
document's caret is diffed the way the boxes are: which tab, where its caret sits,
where its selection is anchored. The hold belongs to the tab, not to the window,
because the caret belongs to the tab; `caretSolid` is a property of the run, so the
frame that ticks hands it to whichever tab is showing.

The harness asks the same question as `caretOn` and calls it `edCaretOn`. `76-caret-away`
and `77-caret-back` are the picture pair: the same document, the caret gone in one and lit
in the next, and the frame counts around them measured rather than derived (25 frames is
416.7 ms, which is the half-period to within a rounding - a sweep in 25-frame steps lands
on the boundary, so the sequence was read off a run before it was pinned).

The caret's movement is 32 to 42 pixels in a column
two pixels wide and one line tall, measured by diffing the images rather than by
reading screenshots. The harness fails loudly - `unknown state
'edCaretOn'` - when it is asked about a state it does not have.

## A row of tabs wider than the row it sits in

Seven query tabs do not fit between the explorer and the edge of a 1280-wide
window. The strip scrolls: the painter stops drawing at the edge and `ui_tab_hit`
answers only for the tabs drawn, so the picture and the click end at the same
place - pointing at the blank strip past the last drawn tab does not switch to a
tab nobody had seen, and the arrows reach every tab. The result-set row takes its
room from the same helper: `settab.N` buttons that took a *share* of the row would
give eight answers eight unreadable slivers, and a ninth would narrow the other
eight.

One helper owns both rows (`ui_strip`), so a row that scrolls in one
place and a row that runs out of window in another cannot be two answers to one
question:

* **The arrows take their room out of the row before the range is measured.**
  `ui_strip_geom` decides whether the row overflows, and if it does the viewable
  width becomes `w - 2 * UI_STRIP_ARROW` first. A row that grew arrows must not go
  on claiming the width they are standing in, or the last tab hides behind the
  arrow that was added to reach it.
* **An arrow press moves one thing, not a screen.** `step` is one tab (160 px for
  a query tab, `setTabW + gap` for an answer, both measured from what the row
  itself spends). An arrow that pages by a screen hides the tab you were looking
  at, which is the tab you were using as your place in the file. The wheel gives
  half a step per notch, the convention the editor and grid already used.
* **The row follows what was chosen, but only when the choice changes.**
  `ui_strip_follow` compares against `lastItem`. A row that re-centres on the
  current item *every frame* cannot be scrolled away from it, so the three tabs at
  the end you wanted to look at would stay out of reach forever; a row that never
  moves puts the tab you just switched to off the end of itself. Closing a tab sets
  `lastItem = -2` because the tab at that index is now a different tab, and
  everything after it slid a tab's width sideways.
* **Scrolling is not choosing.** `ui_tab_hit` returns `-2` for an arrow so a press
  on one cannot read as a press on the tab underneath it, and a press on either
  row's arrow moves the row and leaves `a->cur` / `setShown` alone.

The answer row became a row of its own in the tree (`settab.row`, `clip = 1`,
`scrollX = -off`) and its buttons became content-sized at the widest sentence the
row can ever say ("Result 32"), so adding an answer never slides the ones already
there. Its old spacer node is gone; the count sentence is placed by the parent, and
the row keeps `UI_STRIP_ARROW` px clear at each end whether or not it overflows - a
tab that sits under the arrow only when the row happens to overflow is a tab that
moves when a ninth answer arrives.

`test/scripts/strip.script` (9 shots) is the part a picture cannot carry: that the
row overflows (`tabOver`, `setOver`), that it is already looking at the current tab
(`curIn`, `setIn`), that two notches and eight arrow presses stop at the end of the
range rather than scrolling the row off its own screen (`tabsatmax`, `setsatmax`,
with `tabMax`/`tabOff`/`setOff` printed rather than remembered), that the answer at
the end can then be clicked and reads 8 (`clickset 7`, `expectcell 0 1 8`), and
that pressing where the app *painted* an arrow (`clickarrow`) moves the row without
changing which tab or answer is current - asked at a half-notch offset, which is the
moment an arrow usually stops being pressable.

## Screenshot sessions

`src/main_headless.c` runs the *real* UI code - the same `ui.h` the desktop
binary uses - against an offscreen FBO, driven by a script of input events
(`test/scripts/session.script`). Each `shot` line writes a PNG and prints a
hash of its pixels:

```
shot 03-results          hash=0414ba21109dbaee  1280x800
```

The session covers startup, menus, execution, sorting, grid scrolling in both axes,
the explorer tree and its expansion, splitter dragging, editing and undo/redo, code
folding, the find bar, tooltips, tab creation, window resizing, mouse selection, the
cursor asked for over text and over a splitter, failed connections, context menus, the
completion popup, the connect dialog, the results grid's bars and paging, the minimap,
several connections open at once, the profiling overlay and the 2x display. The scripts
themselves are the specification, and the per-script domain map - which area of the app
each Windows-battery script exercises - is
[test/scripts/domains.json](test/scripts/domains.json).

**307 screenshots in all** - the lines of [test/shots.sha](test/shots.sha), across the
43 scripts the Makefile's `SCRIPTS` list runs into one folder. Nine of those scripts are
Linux-battery-only; the Windows batteries replay the other 34.

The connect shots carry a claim a screenshot alone cannot make. The document is
emptied before the dialog opens, and every typing step is followed by
`expect docLen 0`: the keystrokes went to the box, not to the editor behind the
scrim. `expect fieldlen 29` and `expect fieldcaret 3` say the same thing from the
other side - the dialog is holding what was typed, and the caret is where the
editing put it.

A screenshot proves what was drawn, which is not always what happened. The script
can also state facts about the application's state, and a fact a script states is
a fact that can regress:

```
expect errLine 1        # the line the engine named is the line that is marked
expect caret 15         # byte 15 is "SELECT * FROM ...": the jump went to the
                        # statement, not to the top of the document
expect docLen 19        # keys typed in front of a dialog never reached the editor
expect tabs 10          # the tab closed only after the answer was given
expect modal 0
```

A shot named
`55-error-jumped` is taken after clicking the error message in the Messages pane,
and the click resolves the node by name: `clickid results 114 17`. The results
pane in the full session is 38 px shorter than in the isolated test that wrote the
line, so an absolute pixel click lands below the row while the pixels stay stable
and nothing complains - the shot shows the caret where its name says it
should be. Absolute coordinates remain where the coordinate *is* the thing under
test - clicking the centre of a named dialog button proves the hit test against
the panel's real geometry.

The script language is a line per event: `size`, `move`, `press`, `release`,
`click`, `clickid`, `mclick`, `dbl`, `wheel`, `key`, `char`, `action`, `text`,
`connect`, `frames`, `dump`, `tabs`, `tree`, `grid`, `msg`, `layout`, `hit`,
`ctx`, `inl`, `shot`, `expect`.

`mclick type|auth|field <index> <dx> <dy>` exists for the same reason `clickid`
does, and one stage further: the connection dialog's panel changes height every
time a row appears, so a script written against one set of pixels stops pointing
at anything after the form grows. `mclick` names the part - the second cell of the
connection-type control, the server box - and the harness resolves it against the
geometry the drawing is using. There are also `type` (a whole quoted string typed a character
at a time), `titlebar` (show or hide the client-drawn title bar) and `prof` (print
frame timings). `dump` prints the application's state as one JSON object - the
editor's geometry, caret and scroll, the grid's column widths, every scroll bar's
track and thumb, the open dialog's panel and button boxes, and for a form dialog the field boxes,
the two segmented controls, which box has the caret, and the length and caret of
every field - which is what makes an assertion like "the click landed on the
button it names" writeable at all.

When a hash does change, `python3 tools/pngcrop.py build/linux-x64/shots/55-error-jumped.png
280 100 700 190 2 /tmp/x.png` cuts and magnifies the patch named by the diff, with
no image library involved. The hash says *that* something moved; the crop says what.

The desktop binary answers to a set of environment variables, all of them there
because a bug that only happens on a real desktop has to be asked about from outside
the build: `SQLO_MOUSEDUMP=1` prints every button event with the coordinates the UI
will act on, plus the open dialog's panel - which is how a click that landed 60 px
from where the pointer moved got pinned to the window centring itself rather than to
the hit test; `SQLO_KEYLOG=1` prints key events, and `SQLO_KEYLOG=/some/path` writes
them to a file, because a double-clicked `.exe` has no stderr to print to;
`SQLO_CARET_SOLID=1` holds the caret lit, so a picture taken at an arbitrary moment is
a function of the state and not of the clock (the headless harness pins its clock by
counting frames and measures the blink that way instead); `NG_DUMP_ATLAS=1` writes
the baked glyph atlas; `SQLO_RESIZE_DEBUG=1` prints every window size the program is
asked to draw a frame at, which is how a resize that looks like a stretched picture gets
decided into "the window system never sent the intermediate sizes" or "they arrived and
this program sat on them"; `SQLO_CONFIG_DIR` says where the saved-connection file
lives, which is what lets a script draw a list it seeded instead of this machine's;
`SQLO_CLICKDBG=1` traces clicks and every maximise/restore transition, so a click
that landed nowhere can be read against the window's own z-order; `SQLO_GATE_DEBUG=1`
prints the shot gate's counts - frames since the driver signed off, identical frames
in a row - which is how a picture taken "too early" is decided into flake or
ceiling; `SQLO_DXSCISSOR=1` (D3D11) logs every scissor rect that reaches the API
and the core clip it came from, so a field run can confirm the clip mechanism;
`SQLO_WIN_DRAG=manual` (Win32 only) switches the hit test off and restores
the SetCapture/SetWindowPos drag loop, the field fallback for when the hit test
misreads the pointer; `SQLO_WIN_NC` (Win32 only) picks the window frame - `narrow`
for the thin ring, `system` for the shell's own, the custom hand-decorated one
otherwise; and `SQLO_CURSORLOG=1` writes one line per pointer motion to
`cursorlog.txt` - the cursor decision plus every state field it reads, the mirror
for the "arrow over text after release" report.
None of them changes what the app draws for a person: each one only says what the app
saw, or where it keeps its own file.

`make session` compares those hashes against `test/shots.sha`, so a change that
moves a single pixel fails the build instead of being noticed a week later. The
baseline only moves with `make session-update`, and the new hashes are looked at
by eye before it does.

Windows renders through the D3D11 rasterizer, which differs from GL in the last
bits, so the Windows build keeps its own baseline: `test/shots-win-d3d11.sha`,
**recorded on a real Windows box**. `make build/win-x64/headless.exe` cross-builds
the session harness (the D3D11 backend, no window, offscreen FBO);
`python3 tools/winsmoke.py` uploads it and the battery to the Windows Server
VM and replays it there natively over SSH - `--mode record` writes the baseline
from the VM's hashes, `--mode verify` grades every later change against them.
The `.pi/skills/winvmsmoke` skill drives that gate (host, credentials,
troubleshooting); `tools/winshots.sh` is the same battery as a POSIX shell
script, run on the Windows machine itself when a shell is available. Wine's
D3D11 pixels are never used as a baseline source - the real machine decides.
`make session-asan` runs the same script under
ASan/UBSan and demands both the same pixels and no report; the TDS build's
session demands the same pixels again with the SQL Server backend compiled in.

Three properties are treated as contracts:

* **Determinism.** The same script gives the same hashes run to run, and across
  `-O0`, `-O1` and `-O2`. Animation is therefore a fixed-point step (1/256 per
  frame) rather than a floating-point decay, so the compiler cannot reorder it.
* **Clock neutrality.** The status bar prints "executed in N ms" straight into
  the pixels, so the headless harness installs a virtual clock
  (`ng_set_clock`): `ng_now_ms()` follows it, `ng_real_ms()` stays the
  wall clock the profiler uses. Without that an ASan build measured 1 ms where
  a normal build measured 0, and every screenshot after the first query
  differed.
* **Backend neutrality.** The same hashes come out of a SQLite-only build and a
  `SQLO_TDS=1` build: the database layer must never reach into the frame.
* **Optimisation neutrality.** with or without LTO, with or without the sanitizers,
  at `-O1`, `-O2` and `-Os`: same hashes, same batcher counters, same measured glyph
  ink. An optimisation or sanitizer change is therefore a size and speed decision and
  nothing else - it cannot reach the screen.

The harness is code as well, and its bugs sit behind green hashes. `press`,
`release` and `click` dispatch on the whole command word: dispatch on the first letter
makes `release` match the `r` that begins `rrelease`, every press-and-release pair
becomes a left press followed by a right release, and no click fires. A click that works
is worth one test of its own, which is why the second click on a menu title - the one
that closes it - is in the script.

## The top of the window

The claim on the table was "the palette is too flat". Measuring it said something
narrower. `tools/contrast.py` reads a rendered shot and reports the WCAG ratio of every
boundary the app draws; `tools/regions.py` does not name rectangles by hand - it replays
the session script up to the named shot, runs the same `layout`, `dump` and `grid`
commands the session uses, and derives every rectangle from the geometry the application
painted for that exact frame, so a hand-written rectangle cannot sit in the wrong surface
and a "furthest colour in luminance" search cannot land on sub-pixel fringe.
`python3 tools/regions.py <shot>.png` regenerates `build/regions.json`;
`python3 tools/contrast.py <shot>.png` prints the table. The path box is painted over the
layout tree, so the run that grades it is told the dialog's own `dump` geometry and the
script that opened it (`--script`, `--shot`), and the saved connections a third time with
`--seedconn`, a fixture connection file. The tool states what it cannot measure - a
region a popup covers, sub-pixel glyph ink at 11-13 px, a box the app leaves empty -
rather than inventing a number, because a silence is worse than an error.

With the rectangles coming from the app, the numbers say:

* the chrome steps over the menubar (1.12 against the toolbar), and the results header
  carries a gradient and a `th_border` rule (1.45 against the body, 1.60 for the rule);
* the toolbar and the tab strip share one colour, `th_panel_bot` `#252526`, with nothing
  drawn between them;
* the saved-connection rows, graded off the dialog's own rectangles: the row band is the
  panel at that height (1.01), the hovered row's band is 1.14 against it, Remove is 1.14
  against the row, and the path box's offers are 1.17 - one decision about what a
  highlight is worth, spent in the same currency. The row labels come back `not measured`:
  at 13 px a label's ink is a fifth of its own box.

The tab bar fill and hairlines follow the theme's own currency: the strip is 1.15 off the
chrome by colour and 1.41/1.47 across the rule, the same currency the theme already
spends on the gutter rule (1.18) and the grid header rule (1.60).

`NG_TABBAR_H` is 30: 1 px hairline + 3 px headband + 26 px tab, which puts a 14 px close
glyph at y+10 and the accent rule at y+3; an odd 29 px bar would sit the glyph at y+9.5,
on a half pixel. The metric is written down instead of being derived from somewhere else.

## A function nothing calls is still a function someone has to read

`make deadcode-check` answers "which functions in `src/` does nothing call?", and `make
test` runs the same check and fails the tier if the answer is not "none". The
compiler cannot tell us: every module here is a header, and a helper included by
two translation units would warn at every inclusion that does not use it, so the
helpers carry `NG_MAYBE_UNUSED` - the same attribute that makes the header layout
work switches off the one warning that would have caught this class of bug.

The report has three answers, not two: **dead** (no mention in `src/` and none in a
test - delete it), **test-only** (nine of them: the app has no reason to keep them
and a test is the only thing that would notice if they went - a standing question,
named rather than hidden), and **live**.

Counting `name(` is the obvious implementation and it is wrong: `ui_draw_grid`,
`ui_open_into` and `sqlo_host_shot_rect` are reached through function pointers in
the node tables. A use is any mention of the identifier, with comments and string
literals stripped first - this program writes about its own functions in comments
constantly, and a sentence in a comment is not a caller. A declaration is subtracted
back out, and recognised as a declaration only when it starts at column zero with
`static`: otherwise `return ui_open_into(...);` is a call that looks like a
prototype.

Every candidate is read before it is deleted: `ui_mouse_dbl` looks like a host API
entry point until it is read next to `ui_mouse_press`, where the second press of a
double click *is* the gesture, derived from `NG_DBLCLICK_MS`. The harness
synthesises double clicks from two press/release pairs and never calls it.

Deleting dead code changes not one byte of the binary, because an unused internal
function was never in there. What they cost is elsewhere - the next person who
reads one assumes something calls it, and may fix a bug in it.

## A node tree that runs out loses its subtrees in silence

`ui_vm_add` answers `-1` when it has no room - the pool is full, or the parent's
child list is - and its callers do something worse than ignoring that: they pass the
returned index to their own children. `-1` is not a node, so every child under a
refused node is refused as a bad parent, and what disappears is a whole subtree. The
convenience wrappers (`..._panel`, `..._button`) set their properties only `if (i >=
0)`, so a dropped node loses its label, its callback and its colour as well. Nothing
on screen says any of this happened.

The root counts refusals (`dropped`) and remembers why the *first* one happened
(`dropWhy`: pool, bad parent, or child list), so a cascade names its cause instead of
multiplying. Six statistics carry that into both halves of the harness
(`nodesUsed`, `nodesCap`, `nodesDropped`, `nodesWhy`, `kidsMax`, `kidsCap`), eleven
unit checks fill both limits and pin where the blame lands, and the session asserts
that nothing was dropped.

The numbers, measured rather than remembered: **221 of 512 nodes**, and the widest
node carries **32 of its 64** child slots. The node tree is built once, at startup,
by one function - nothing in this program adds a node afterwards, because the things
that grow with the user's data (explorer rows, grid cells, tab strips, the minimap's
bars) are *painted* by custom nodes rather than being nodes themselves. So the pool
is a compile-time fit today, and the pinned `expect nodesUsed 221` is a budget
rather than a fact: the day something starts building a node per row, or a node per
tab, that line has to change, and that is the moment the cap becomes a conversation
instead of a truncation nobody notices.

## The dump and the assertions

The harness' `layout` verb prints a JSON of the settled layout - every panel, box, row band,
scroll bar and dialog rectangle - and `expect <name> <number>` asserts a fact about
state. They are two readers of one subject, and they are one account of it: every
scalar key in the dump is a name in `stat_value`.

Two accounts of one subject would be a hole. The contrast tool crops its samples by the
dump, and the scripts assert the state that put those pixels there. If the two
disagree, the tool is measuring a rectangle nobody asserted, and a green suite is
saying something about pixels that were not measured.

So the JSON goes through the same door. Every scalar key in the dump is a name
in `stat_value` (`jnum("gutterW", "gutterW")` rather than a `%d` and a struct
member), and a key that names no statistic prints

```
FAIL the layout dump names a statistic the harness does not answer: gutrW
```

instead of a hole in the JSON - which the Makefile's `^FAIL` selection picks up like
any other complaint. What stays hand-written is what has no scalar answer: the
rectangles, the per-row bands, the per-tab flags, the bars, and the one float -
milliseconds a batch took, which no `long` gives back without rounding a tenth
away. The route is checked by capturing both outputs: **every
statistic answer and every JSON line byte-identical.**

Naming the facts for the assertions, rather than only for the dump, makes them
assertable: the window and split sizes, the editor's
line height and scroll, the tree and grid scroll positions, the result set's row
and column counts, and `mHot`/`mConnHot` - which saved-connection row or which
path offer the pointer is holding open. Those last two are the reason the contrast
pass can grade a hovered row's text against the panel *at that row's own height*;
a script could not ask them, so a row that stopped being hoverable would have
surfaced as a contrast report about a row nobody was hovering. They go through
`ui_path_hot` and `ui_conn_hot`, which are the same functions the drawing and the
click test use: one rectangle, three readers.

## A frame the size of the query

The Windows binary is compiled with `-fstack-usage`, which prints the biggest frames this
program owns in bytes, with the vendored code excluded. Two frames used to be the size of
the query itself - a `dat_result` array and the whole clipboard text - and they sat
*inside* `dat_db_exec`, where SQLite recurses on the shape of the query: a deeply nested
expression tree is stack the query asks for, not stack the console asks for. Both buffers
are `static` now, and the choice is stated rather than smuggled: malloc has no answer
when it fails - the app would have to print "out of memory" in a sentence no test can
produce - and the peak memory is the same either way, it just stops being the stack's, so
the render path's no-allocation rule stays unbroken. `ui_execute` measures 2,560 bytes.

What was deliberately left: `ui_intelli_open` at 40,864, `sqlo_ed_toggle_comment` at
32,848 and the SQL tokeniser's frame at 24,928. None of them sits over a recursive call,
and a `-fstack-usage` build says so before a crash does if one ever starts.

## The split of `ui.h`

`src/ui.h` is the application's state plus the sections it includes. The sections are cut
into files by one rule, stated in `ui_misc.h`'s own header rather than remembered: **a
section under 300 lines of code is a section of `ui_misc.h`; a bigger one stays a file of
its own.** Each section file states its own rule in its header comment: included by
`ui.h`, in this order, and nowhere else. Every function is `static` and the node tree is
built once, so the whole of `src/` is one translation unit - the split files are one file
cut into pieces, a section may call what is defined above it, and where the order is not
free it is paid for in forward declarations the compiler counts rather than an estimate.
The split is reviewable because the preprocessor sees the same text in the same order,
and the session says the reshuffle moves no pixels.

## The frame's numbers, on the screen that is spending them

`prof [n]` in a script has always printed a frame time and the batcher's counters, but a
number in a terminal is a number argued about afterwards. `F6` puts the same counters on
the window, updating, top left, where the eye is not looking for its own query.

**`F6` and not `F3`.** `F3` is find-next, which people use; no debugging overlay takes a
key that is already an editing key. `F6` was free.

**What "CPU time" means here, and what it does not.** The percentage is the process's
own CPU time - user and system, every thread of this program, the swap included - over
the wall time of the window that just closed. The host supplies the process's CPU clock
(`hudCpuRead`), and the overlay reads it once when a window closes, never per frame,
because a clock read per frame is a syscall per frame. So the percentage is what this
process consumed of the machine it ran on, not the card's busy time: a frame held up by
the card counts the wait this program spent in it, not the GPU's work. The program draws
continuously rather than on damage, so an idle frame is a frame like any other, and the
fps line is the honest place to see that nothing is happening.

**The counters are the frame's own, because the first version's were not.** The batcher's
counters run for the life of the process and the profiler resets them, so the overlay
takes deltas and re-syncs on a counter that went backwards. And a glyph is a quad: the
overlay draws three lines of text, about 200 quads, and the first version reported
1 459 quads a frame in a session the profiler measures at 418. The cost of measuring was
in the measurement. Now `ui_hud_draw` counts what it submits and `ui_hud_note` takes
that back out of the delta, and the overlay's own shot reports 419 against the profiler's 418.

**Pressing the key starts the measurement.** Turning the overlay on resets its window
and takes the CPU clock's baseline with it; without that, the first window after the key
divides counters that have been running since the program started by the three frames the
new window has seen, and the first numbers are wrong by an order of magnitude - the
opposite of what an overlay is for.

**A screenshot of a wall clock is a flake.** The overlay's frame times come from the
clock, so the plain build and the sanitizer build photographed the same session returned
different pixels for reasons that have nothing to do with pixels. `hudframe <ms> <cpuMs>`
names the frame the script is photographing. The batcher counters under it are not named:
they are the app's own, and they are the same in every variant, so the three new shots
still show what the overlay measured rather than what it was told. Everything else about
the overlay is off by default and stays off in every script run, which is what keeps it
out of the 150 pinned statistics except as `hud 0`, `outline 0` and `seams 0`, and out of the regions the contrast
passes measure.

**`Shift+F6` draws the seam of every quad.** A frame is a pile of rectangles of nearly
the same colour, and the pile is the design: two panels the same colour read as one
shape, which is what they are supposed to read as. It also makes the question "why are
there 1 250 quads in a frame that shows eleven things" unanswerable by looking. `Shift+F6`
puts a one-pixel red line just inside every quad the frame drew, and `Shift+F6` again
takes it away. `Shift`, because `F6` alone already means something and this is the rarer
of the two questions.

Three decisions in it are the interesting part.

*Inside* the edge, not on it: a line on the boundary sits on the neighbour's pixels too,
so two adjacent quads get one line between them instead of two - the opposite of the use.

Drawn at the end of the frame, not where each quad was drawn. A quad in a glyph batch is
drawn with the atlas and a multiply, so a red strip emitted inside that batch is a strip
of the atlas tinted red: over text it is not a line at all, which is exactly where the
edges want seeing. The rects are collected while the frame is drawn and emitted once,
afterwards, in one solid batch on top of everything. The pinned shot measures the
difference: drawn in place, the overlay is grey where the text is - 32 020 red pixels
instead of 52 245.

Not counted as quads. The overlay prints what the interface costs, and a debug aid that
inflated the number printed next to it would make that number worth nothing. The seam
strips go through the same vertex emitter but a counter of their own, `seams`, which is
also the assertion that the feature exists: a flag that flips while `seams` stays 0 would
be a variable and not a feature. Four mutations fail the pinned shots - no hook on a
quad, every seam drawn at 0,0, the list filled and never drawn, and `Shift` no longer
required - and two of the four are invisible to any assertion except a pixel one, which
is why the shot is pinned next to the counters.

## Several connections are open at once, and the tab says which one it is using

The explorer holds a slot per
open connection - `SQLO_LIVE_MAX` of them, eight - and the explorer draws all their
trees, one under the other, in the order they were opened. The toolbar's right-hand end
names the one the tab in front of you is talking to, which is the half that makes the
forest usable: three servers open and a query that runs somewhere unspecified is a query
about a table that may not exist.

**The tab answers that question, not the last Connect.** A tab records which connection it
was written on (`ui_tab.live`) and **keeps it for the life of the tab**: the connection in
front of you is derived from the tab (`ui_live_sync`), never remembered separately, so the
editor, the grid, the completion list and the label all follow the tab and cannot be left
naming a connection some other tab moved to. Two tabs may sit on the same connection, each
with its own text and results; a query that wants a **different** connection gets a tab of
its own, which is what a second Connect opens when the tab in front already has one.

Nothing in the Object Explorer moves a tab between connections. Selecting a row in another
connection's tree says what you are looking at, not what your query talks to; scripting a
SELECT for a table in that tree opens a tab for that connection and writes it there. The
older rule - the click re-aimed the current tab - was the one that surprised people: it
changed both the connection and the query of a tab the pointer never touched. A tab whose
connection is closed says `Not connected` and keeps its text; it is not quietly adopted by
whichever connection happened to take the freed slot, which is what a remembered slot index
does when the array shifts. The row still says which connection owns it (`dat_obj.owner`, inherited from the root and
stamped by the app, because only the app knows which slot a root went into) - so opening a
lazily-read branch asks the node's connection rather than whichever one happens to be
current.

**Already open is not the same as failing to open it again.** A file or a server already
connected is brought forward rather than reconnected: its expanded branches, its
lazily-read columns and its prepared state survive, and the explorer is not asked to show
one server twice. That is the rule the saved list already used (`dat_conn_same`: a login
is not part of an address) and the rule the tab strip already used for a file named twice.
SQLite's address is its file, compared with `dat_path_same`; a name that is not a file -
`:memory:`, a URI - is *not* the same place twice, because every in-memory database is its
own. Such a connection replaces the unnamed one in front of it rather than adding a second
tree that says `SQLite (memory)`: two rows with those words and nothing to tell them apart
is the explorer's least useful feature.

**Two refusals.** Reaching the cap says so in the dialog - "This session already has 8
connections open. Disconnect one first." - because making room by closing a connection
destroys a tree somebody had open, and a click on Connect did not decide that. And a
connection that *fails* to open changes nothing: it is opened into a temporary record and
moved into the slot only once it worked. The first version closed the slot before opening,
so a wrong password took the working connection with it and left a row in the explorer that
opens nothing.

**Disconnect answers one connection** - the one in front of you. Closing every tree to
answer one click would throw away the work the explorer exists to show. The slots after the
one closed move down, because the explorer lists them in order and a hole would be a row
that names nothing, and every owner index below the hole is re-stamped.

**One door for opening a connection** (`ui_live_open`): the Connect dialog, a file named on
the command line and a scripted session. Three callers each building their own tree is
three chances to forget the owner stamp. The harness's `connect` verb opens the next
connection without closing the current one: closing it would switch off the tab you are
typing in.

A SQLite connection opened with no file named records its own name as `:memory:`
instead of leaving the field empty: the Connect form refills from the connection the tab is
on, and a box that says nothing about the database in it is a worse prefill than the name
SQLite gives it. `dat_conn_is_file` still refuses that name as a path, so the picker is
never handed it. Four shots and six pinned statistics (`nlive`, `curconn`, `tabconn`,
`treeown` among them) say the state as well as the pixels; the Linux binary grew 4 096
bytes.

## What a pixel is, and what the display says about it

The renderer scales: every quad, rectangle and scissor is
multiplied by `uScale`, and the manifest asks Windows for per-monitor DPI awareness.
The number comes from the monitor: without it, on a desktop set to 200% the window
is 1 280 *device* pixels - half the size it asked for -
and the text is a 13 px bitmap stretched to 26.

**The scale is read from the monitor the window is on**, not guessed from the screen
size: Windows answers with `GetDpiForMonitor` over 96, X11 with `Xft.dpi` over 96,
Wayland with the output's scale factor. If the display says nothing, the answer is 1
and everything is the size it always was. The window is then sized in the units it was
asked for (`1280x800` means 1280 logical pixels, which is 2 560 of them at 2x), the
pointer is divided once at the door where it arrives, and a resize converts the window
manager's pixels back into the layout's.

**The glyph atlas is the only thing that baked the number in**, so it is the only thing
that has to be baked again. A face holds two lists: `base`, the sizes a person sets
(`Ctrl` and `+` walks this one, so the two controls cannot fight), and `sizes`, the same
sizes multiplied by the scale, which is what is rasterised. Everything read back out of
the bake - advances, ascents, tab stops, glyph boxes - is divided by the scale again, so
a row of 13 px text is a 13 px row at every scale and the shader's multiplication lands
on a bitmap that was already that size.

**Drawn rather than stretched is a measurable difference.** The same window at 2x was
compared with the 1x render stretched to 2x: 8 262 hard edges (a step over 100 of
luminance) against 174, and the largest single step is 230 against 115. The stretched
one has no edges at all, which is what "the font is fuzzy on a scaled desktop" is.

**The atlas costs, and the cost is paid where it shows.** At 2x the glyph bitmaps
quadruple in area. The columns double with the scale (1 024 to 2 048) so the height stays
near 8 192 rows rather than the 16 384 a single-width shelf reaches - a height no driver
promises to have, and the answer to exceeding it would have been blank text.

`SQLO_SCALE=2` says the number by hand, for a desktop whose number does not match the one
set in its own settings, and for the test that wants a 2x display without having one.

The harness says it too (`scale 2`), because what is under test is the application's
answer, not X's: `expectbaked ui 13 26` asserts that a 13 px label *is* a 26 px glyph,
and `scale`, `fbw` and `fbh` are pinned so the framebuffer the shot is taken from cannot
quietly stay at the old size. Three shots - one, double, and back again - and 75 new
checks in `test_text.c` (355 in all), which compare the two atlases size for size,
height for height and click for click: a pointer lands in logical pixels, so the letter
it picks may not change with the display.

## The icon sheet is baked too

An icon is 16 logical pixels whatever display it is drawn on, and one 128x128 sheet is 16
texels per cell: on a 2x display those texels are stretched - the one thing in the window
still doing it, because the fonts had already been moved to baking at device size and the
sheet had not. `tools/mkicons.py` already re-expressed its geometry for a bigger cell -
the motifs are written on the 16 grid and `scaled()` puts them on any grid, rounding
stroke widths rather than scaling them so an edge at 2x is still on whole pixels - so the
second sheet is one flag, not a second drawing: `res/icon32.png`, the same 60 shapes,
256x256. `ng_sprites_load` picks the sheet by how many *device* pixels an icon is going to
cover rather than by whether the scale is above 1: at 1.5x an icon is 24 device pixels,
and halving the 32 px sheet is nearer 24 than doubling the 16 px one is. Two things are
kept separate to make that safe. The sheet's cell is a texel count and the icon's size is
a layout size; `ng_sprites_draw` takes them as two arguments, because taking the first as
the second is how a 2x sheet would draw a 32 px icon into a 16 px row. And the cell is not
assumed to be `NG_ICON_SIZE`: the generator lays both sheets out in 8 columns, so the cell
is the sheet width over them, and a sheet that disagrees with the header is reported
rather than drawn as half a glyph.

## Dragging a corner: the window resizes, and the layout has to follow

A window dragged from its corner is not one resize. It is a run of sizes, one per
intermediate position of the pointer, and the picture has to be drawn at each of them.
What a person sees when that does not happen is not a broken frame but a *scaled* one:
the last picture drawn, stretched to the new window until the button comes up. The
program already asked the window what size it was on every frame (`follow_window`, and
the reason is in the comment above it: a window manager that maximises or tiles does not
always send the message the handler waits for). Asking was not the missing half.
**Being asked was.**

The platforms stop asking, in different ways:

* **macOS** never latches: the window carries the native title bar, so the window
  system itself owns move and resize and the manual pointer loop is never run there.
* **Windows** runs a drag-resize inside `DefWindowProc`'s own modal loop. That loop
  dispatches messages; it does not return to this program's frame loop, so for the whole
  drag the frame loop never runs and nothing is drawn. `RGFW_ADVANCED_SMOOTH_RESIZE`
  makes RGFW put a `SetTimer` up on `WM_ENTERSIZEMOVE` and `KillTimer` it on
  `WM_EXITSIZEMOVE`, which keeps messages arriving - but a message that only *queues* an
  event for a loop that is not running is a message nobody reads. The frame therefore has
  to be drawn from the other road in: `RGFW_setEventCallback` handlers run
  synchronously, inside the window proc (`RGFW_eventQueuePushAndCall` - the "AndCall" is
  the whole point), so `run_frame()` is called from there. The Windows binary imports
  `SetTimer` and `KillTimer` (`objdump -p`), so the path is compiled in rather than
  merely defined; that is as far as proof goes on a machine with no Windows desktop to
  drag. `SQLO_RESIZE_DEBUG=1` prints every size the callback is asked to draw, which is
  how to tell on the machine that matters whether the window system sends a run of sizes
  during a drag or one at the end.

So there are two roads to a frame, and one function at the end of each: the loop in
`main`, which runs when this program decides to draw, and `on_window_event`, which runs
when the window system decides this program has been asked for a picture and is not
listening to its own loop. The guard between them is `gInFrame` - not for the drag, but
for the ordinary frame, because the callback also fires while `run_frame` is pumping
events of its own, and swapping buffers in the middle of a frame is a half-drawn
picture.
* **X11** leaves the decision to the window manager. One that composites will scale the
  old contents unless the client says it can keep up, which it says by advertising
  `_NET_WM_SYNC_REQUEST` in `WM_PROTOCOLS` and handing the compositor a counter to wait
  on after each intermediate size. A client that does not advertise it gets a stretched
  picture however ready it is to draw, because it is never asked for the frames. The
  counter is made by functions RGFW loads out of `libXext` at run time, so a failed load
  costs nothing louder than a resize that goes back to being scaled - which is why
  the check reads the property off the live window with `xprop` instead of trusting
  the `#define`.

The check asks `xprop` for `WM_PROTOCOLS` alone: asking for the atom name directly is
decoration, because when a property is missing xprop prints the name back -
`_NET_WM_SYNC_REQUEST_COUNTER: no such atom on any window.` - and a grep for the atom
name matches that. With the define removed it
says `FAIL: the window does not advertise _NET_WM_SYNC_REQUEST`.

**The pair that tests the program's half** is H and I: the same window size arrived at
two ways. H starts at 1280x800 and is resized in three steps with waits between - the
driver's `size` verb, one `XResizeWindow` each, which is what a drag is from the
client's side. I is started at 900x600. Same crop, and the two pictures must be
byte-identical: if H drew the layout it had made for 1280x800 and stretched it, H is a
different picture. They match.

The results panel's height (`a->resultsH`) is a third of the body, recomputed on
resize rather than clamped: a clamped pixel value keeps the panel a window dragged
from 800 px tall to 600 had when it was a third of the taller one, and the answer that
had been proportional comes out more than half the window. It is a third of the body until
the splitter is dragged, and the person's number
thereafter (`a->resultsSet`), because a splitter someone moved is their choice and a
resize has no business moving it. The pinned numbers carry that rule - `resultsH`
169 where a clamped value kept 229, `edH` and `mmH` up by exactly the 60 px the panel
gives back - and every screenshot taken after a `size` command in the session carries
it with them.

## Performance

The headless driver carries a profiler (`prof [n]` in the script) that reports the
batcher's counters alongside a wall-clock frame time:

```
prof 120 frames:    0.701 ms/frame | quads=411 draws=63 statebreaks=24 scissors=15 rounds=15
```

That is software rasterisation (llvmpipe), the slowest configuration we ship to. The
batch capacity is 8192 quads, so a full screen of text fits in one batch. The counters are
as much a regression check as the timings: they are identical across the optimisation
levels and the named builds (plain, ASan, TDS, LTO), which is what lets the frame-time
differences be read as compile decisions rather than as noise.

**The swap waits for the monitor.** A frame loop that is not throttled runs at whatever
the card can be fed, which is a hundred chances a second to be photographed mid-draw and
the whole load for a picture nobody saw. The desktop build asks for a swap interval of 1,
so the cadence is the display's. `SQLO_NO_VSYNC=1` hands the throttle back, which is what
a measurement of the frame itself wants. The interval cannot be measured under Xvfb, where
the software renderer has no vertical blank to wait for.

**The framebuffer is the window, and the window is asked every frame.** The size the
renderer draws into is the size the window actually is; a window manager that maximises
the window on its own does not always send a resize message. The frame reads the window's
real size before it draws, and when it differs from the last frame it re-aims both the
viewport and the layout, so a maximise, a tiling manager or a drag that never announced
itself is corrected in the next frame rather than at the next resize message.

## Testing policy

The render path performs **no allocation**, so every test binary is also built
and run with AddressSanitizer, UBSan and leak detection (`make asan`); the UI
session runs under ASan too (`make session-asan`,
with the X11/Mesa leaks that are not ours in `test/lsan.supp`). A change is not
done until both suites are clean and the session hashes are unchanged, unless the
change is explicitly a visual one - in which case the new hashes are looked at by
eye and `make session-update` moves the baseline.

How much checking costs is itself a decision, so it is measured rather than
assumed. (Development machine, gcc 15.3.) The verification stack, in the order
it runs:

| command | what it proves |
|---|---|
| `make test` | the C suites, the glyph-rasterization digests against `test/atlas.sha` and the dead-code check. The loop *within* an edit. |
| `make session` | the scripted session - 307 shots - compared with the tracked baseline `test/shots.sha`. The loop while iterating. |
| `make asan`, `make session-asan` | the same suites and the whole session under ASan/UBSan/leak detection. Before a commit. |
| `make checkwin`, `make checkwin-self` | the .exe resources read back from the PE, the Windows command line run under wine, and the checker's mutation selftest. |
| `make sqltest` | the live SQL Server tier against 2000/2012/2025 - SQLon is compatible with Microsoft SQL Server and all of its versions (near 100% compatible): opt-in, it needs `SQLO_SQL_SERVERS` and is skipped when unset. |

**A change costs a minute of checking, not an hour, and the hour is available anyway.**
The five places the hour goes, with the cheap answer to each: running the whole battery
for every change instead of the check that change needs (one full pass shares the
renders); rerunning a
suite that can fail on its clock (the flake is then the defect - make the check
state-based or take the clock out of it, because a retry costs more than the fix and
buys nothing afterwards); splitting one working tree into tidy commits by reverting half
of it and verifying twice (stage selectively, or write one commit that names both
halves); writing documentation in the middle of the loop (prose needs no run); and
recompiling the world to look at one screen (the session harness replays a single script
on its own). The
discipline that follows is *probe per edit, battery per commit*: a change that needs
more than about six batteries has a problem in its test rather than in its code, usually
an assertion that cannot fail.

A full pass measured **62 s** at `-j8` with nothing to rebuild, 79 s with a header
just touched, **105 s** from a completely clean tree. Run as separate commands on a
warm tree it costs more, because `shots` is phony and each invocation replays the
scripts: the checks share the renders, so a full pass is best run in one go. The
shared SQLite object is what keeps a clean-tree pass at 105 s.

**The checks run several at once, by default.** How many is a memory
decision rather than a core decision: a screenshot run holds about 300 MB of
resident memory (690 MB under ASan, plus the Xvfb it draws on) and one compiler
job peaks at 663 MB on the sanitised pass over SQLite, so jobs come out of
`min(cores, RAM/1.3 GB, 8)` and `make -j2`, `make -j1` overrides it. One change and no
cleverness: each screenshot variant runs in
a folder of its own, its scratch relative to that, and the 307 hashes come back
identical in all four builds - that identity is the whole point, and it is what
proves a per-variant folder changes nothing but the race.

Three costs that are not paid:

* **The ASan suites do not recompile SQLite 24 times.** One shared
  `asan_sqlite3.o` (and one shared stub-GPU object) is linked into all 24 suites
  and into the ASan headless binary, so the amalgamation is compiled under the
  sanitizer once: `make asan` is 30 s on the current tree at `-j8` (measured with
  the ASan objects deleted first). The plain suites share a single `sqlite3.o`
  as well.
* **LTO is off by default - and the smaller claim is the honest one.**
  Same source, unstripped, measured again at the batch-separator commit: LTO saves 10,232 B of
  1,115,360 B on Linux and 4,547 B of 2,468,057 B on Windows, for a link 14-17 s
  slower and a full rebuild every time the flag flips. `-Os`, section splitting and
  the font subsetter do the heavy half of the size work and stay on all the time.
  `make SQLO_LTO=1` takes the last 10 KB, and the session under the same flag
  (`make session SQLO_LTO=1`) proves the optimiser does not reach the screen, so
  the flag is a size knob and not a behaviour one. On the backend link the same
  flag is worth 354,304 B instead, and is
  on by default there, because the cross-built archives carry LTO too.

What was *not* cut is the repeated run of the screenshot session - plain, under
ASan, TDS, LTO. Those look like one test run four times and are not: the scripts
are identical because the state assertions are the point, and each run drives a
different binary - instrumented buffers, then a second database backend, then the
whole-program link. Drop one and the claim it carries goes with it,
which is why they are named next to the targets instead of left to look like
duplicates.

Screenshot hashes only prove that the pixels are the pixels they were. They
cannot tell that text moved a third of a pixel, or that a stem went soft,
because any change to the font produces "new" hashes that still look plausible.
Anything about glyph placement is therefore measured numerically: a single-pixel
stem drawn at pen positions stepping by 1/3 px, read back off the framebuffer,
asserting that the ink moves with the pen, that no phase loses it, and that the
same pen position renders identically twice. That measurement has already caught
a phase mapping that moved glyphs the opposite way to the pen and a floor
division that shaved a column off most glyphs. The same reasoning applies to shrinking the fonts: `test/test_atlas.c`
digests every glyph before and after any change to how they are stored, and
`make test` fails on a changed digest (see Resources).

The DEFLATE decoder gets the same treatment as the renderer: every vector
round-trips, every prefix of every vector is fed in as a truncated stream and
must be refused, and 4,000 random noise streams must produce an error rather
than a crash or an overwrite - guard bytes around the destination buffer are
checked too. That is how a `lengths[-1]` in the code-length table (reachable
only from a corrupt stream) turns up under UBSan instead of in the field.

**A deleted strip's room is deleted with it.** `ui_grid_geom()` does not subtract
room the row-count strip does not occupy: if it did, both scroll bars would stop
18 px above the bottom of the grid's own pane and a row of data would draw in the
gap under them. `hbarGap` and `vbarGap` are harness stats reporting how far a bar's
track falls short of the bottom of the pane that owns it, read from the geometry the
painting computed; `grid.script` requires 0 on both. The vertical scroll *range*
grew by
the same 18 px, so `session.script` asserts `gsatmax` - the drag ran off the end of
the range, which is where a drag has to stop - instead of pinning an offset that is
a consequence of the pane's height. `ui_grid_clamp()` records the end of each range
rather than only using it, so the test asks the app's own number.


**"At the end of the rows" has to be measured against the record, not against the last
scroll clamp.** `gridMaxY` is refreshed when a scroll is clamped, which is not every
frame, and a scroll parked at a stale zero is indistinguishable from a scroll at the
bottom of the rows - and fetching on every frame would walk a 5 000-row answer to its
end eight frames after a query. `ui_grid_stream` computes the limit from the rows the record holds and the body the
layout just settled, which is also what makes one-page-per-drag true, and `page.script`
asserts it by waiting twenty frames at the bottom and requiring the count to have stayed
put.

**A clipping node's children are clipped to where its children are placed, not to
its bare box.** Both tab rows draw their `<`/`>` at their own ends, and the view
model calls `onDraw` *before* it walks the children - so a tab caught half out of
the row painted its own face over the arrow that was added to bring it back. The
row's `clip` is intersected with `n->x, n->cw`; the children are placed inside the
padding. `ui_vm_paint` intersects a second clip (`x+padL … cw-padL-padR`)
around the child loop only, leaving the node's own rectangle its own. The picture
that shows it is the one taken half a notch from the end, which is why
`strip.script` stops the row between two tabs rather than only at the two ends.

**`w`/`h` are what a node asked for; `cw`/`ch` are what it got.** A click aimed
through `w`/`h` at a percentage-sized node misses: the button asked for
100% of its row (`h = 100`) and was given 21 px, so a click aimed at
`n->y + n->h / 2` lands 40 px below the row and the harness answers
`hit=50 id=results` - a failing assertion about the result grid, produced by a script
that had never reached the grid. A
percentage-sized node has to be aimed at through `cw`/`ch`.

**The wheel asks the leaf it hit.** A turn over the answer row must reach the row,
not fall to `default:` and move nothing: the query row
is drawn by one node, so the leaf *is* the row, while the answer row's leaves are its
buttons, which carry a `tag` and a `tagKind`. `TAGK_SETTABS` is on `ui_ctx_target`'s
walk-up list - without it a right click on an answer tab climbs to the grid and opens
a menu describing a selection that the row knows nothing about.

**An assertion about "is it on screen" uses the same inset as the drawing.**
A `curIn` that measured the current tab from the row's bare edge while
the drawing starts one arrow's width inside it would report a row failing to show the
tab it was looking at in a frame whose picture was correct. `ui_strip_show`'s
callers pass the item's position in the row's own space (`x + aw + i * w`) and
the stat asks the same question the same way.

**An arrow that is only a glyph is a control in one row and a smudge in the other.**
Both rows painted their `<`/`>` on `th_panel`, which is the query strip's own colour
but lighter than the pane behind the answer row - so the same three lines of code
produced something that looked pressable in one place and like stray punctuation in
the other. `regions.py` put it in numbers: a sample inside the arrow's 18 px came
back #28282a, 100% dominant, and against the strip the tool said *"nothing drawn, and
the two colours are the same"*. `ui_strip_arrow_draw` frames the box with `th_border`;
the face stays the panel's, because a flat face plus a fill on hover is this
program's rest state for every button, and it is the frame that says press me. No
region is recorded for the chevron in the contrast passes, and that is the tool
speaking rather than being papered over: an 18 px glyph at UI size carries "only 3
lines [of] ink that could be attributed to this surface - too few to report".

**A directory nothing builds is a binary nothing rebuilt.** The layout rule is
one directory per triple (`build/<os>-<arch>/`), every target writes what its
name says, and `make clean` removes `build/` and `gen/` - nothing is left to go
stale silently. The same shape occurs inside the build
directories: `build/cshots`, `build-lto/rr` and `build-lto/s1` can hold screenshots
left behind by passes that were since renamed or retired. Old screenshots are the
worst stale artifact to leave lying
around, because a tool that reads one reports a number and not a date - which is also
why every size, timing and check count quoted in this file names the commit it was
measured at.

### The SQL Server backend, driven

`SQLO_TDS=1` is in the battery, and every TDS check in it is a check
against a fake: the pixels of a grid fed by `test_db.c`, the type names written by
`tds_typename()` read out of a switch. Everything believed about that half of the
program without a server is believed from `sybdb.h`. `make sqltest` is the tier
that does not do that, for as long as three instances are reachable - 2000, 2012
and 2025, which is the range the code has to survive - and it is deliberately not
part of the default battery: a tier
that fails on a machine with no SQL Server is a tier someone turns off, and a tier that
*skips* silently is worse, because it looks like it ran.

Three programs, one fixture, fourteen labelled checks (`test/sqlserver/`):

```
  test/sqlserver/fixture.sql         types every server has, 3 rows: edges, empties, NULLs
  test/sqlserver/fixture-modern.sql  the 2005-up types, loaded where the server has them
  sqlsrv_load                        runs a .sql file one batch per GO, reports refusals
  sqlsrv_test                        dblib directly: what the library and servers do
  sqlsrv_ours                        libs/data/dat_db.h itself: what WE do with it
```

```
  A  encryption off/request/require   by TLS handshake lines in TDSDUMP
  B  protocol 7.0-7.4 pinned via TDSVER, checked against the wire line
  C  result sets, RETURN values, notices, mid-batch errors, parameters, NULLs
  D  which types each server generation actually has
  E  the same fixture through our own layer: type names, cell text, notice placement,
     the port field, the encryption level, the words the console opens with
  F  the dialog's fields through our own layer, paired with the wire
  G  the program itself (the triple directory's headless-tds) against one refused statement
  G2-G4 the form's ask and the pointer's press, per server: the database the
        dialog names is the database the session lands in, and a press aimed at
        Connect never re-picks the list's rows
  G5  server-free press routing, once for the whole tier
  G6  the standing human simulator: every row the pointer can touch, and the
      server's own answer after each press
  G7  hot exit's reconnect: the remembered connection reopens on F5
  G8  two servers, one after the other - the list never crosses them

`G` is a different kind of suite: it does not run a test program, it runs the binary.
Suites `C`-`F` drive `libs/data/dat_db.h` with a connection that lives in one variable for the
whole run, which is exactly the case that cannot go wrong. A session opens a connection
into a local in `ui_live_open` and copies it into a slot, and dblib keeps a pointer to
the record it was handed (`dbsetuserdata`) - so the driver goes on naming the local's
address after that frame has returned. The first server message writes through it. That
is how `SELECT TOP (1000) * FROM teste` on a 2000 instance - `TOP (n)` with parentheses
is 2005 syntax, so the server refuses it - turned into a process killed for eating the
machine: 262,146 copies of the same message, then `Killed`. `G` asserts the exit status
and counts the driver's own messages, because the fault it guards against is a loop, and
a loop is a count rather than a sentence. It runs the TDS build and fails loudly if that
build reports no SQL Server backend, because the plain binary answers "this build has no
SQL Server backend", emits zero messages, and would pass having connected to nothing.
Point `SQLO_SQL_GUI` at an ASan build of the same binary to get the sanitizer report:
that is how a `stack-use-after-return` in `tds_msghandler` is found (with the
frame named as `ui_live_open`), and no unit suite can find it - the fault needs a server
to send a message, and it needs the copy, which only the session layer does.

**A connection is not evidence.** Every claim that has a trace on the wire is read off the
wire. `A` counts `GNUTLS: level` lines in FreeTDS' own dump, because the three levels are
meaningful only as a set: on 2025, `off` gives 0 handshake lines and connects, `request`
gives 216, `require` gives 369. On 2000 all three give 0 lines - `request` *succeeds and
encrypts nothing* - and the assertion that catches that is the pair: a server that
encrypts nothing under `request` must *refuse* under `require`. If it accepted both, the
level in the Connect dialog would be decoration. `B` pins the protocol through the
environment because `dbsetversion()` and `dbsetlversion()` are both ignored when the
config says `auto`; the tier greps the dump's own `Connecting with protocol version 7.x`
line and fails if the wire disagrees with what was asked.

**The 2000 server rejects `varchar(max)` at parse time, not run time.** Wrapping the
modern columns in `IF @major >= 9` did not work: SQL Server parses a whole batch before it
executes any of it, so the guard's own batch died with "Incorrect syntax near 'max'". That
is why the fixture is two files instead of one with a version branch in it.

**`F` exists because a field the dialog writes can be honoured by the library and still
reach nowhere.** Suite `A` drives dblib directly; `F` drives `dat_db_open` - the function
the Connect dialog actually calls - one level at a time, each in its own protocol dump, and
requires two independent answers to agree: the count of handshake lines the level caused,
and the number the server reports for its own session. Neither alone is the claim. The wire
count says nothing about what our code asked for, and the server's answer says nothing about
what reached it. The same suite refuses port 1444 on a host that answers on 1433, because a
port box that changes nothing about which socket is reached is a box to type into and be
lied to.

**A dblib notice is not an error, and dblib does not say its severity.** On the wire a
severity-10 `RAISERROR` is an `INFO` token (0xAB) and a severity-16 one is an `ERROR`
token (0xAA). Both arrive at the same client handler, and the handler is told the
notice's severity is **0**, not 10. An assertion written as `severity == 10` was a guess
about the library rather than a reading of the protocol, and it failed.

`E` is the suite that can see our own code, and the six things it found on its first run
are the subject of the next section. The tier keeps a separate `KNOWN` count for a defect
that is filed but not yet fixed, so the suite can be green today without a known problem
becoming the baseline; at the commit this paragraph was written it reads:

```
  E 172.29.0.100: 35 checks, 0 failures, 0 known
  E 172.29.0.101: 35 checks, 0 failures, 0 known
  E 172.29.0.102: 35 checks, 0 failures, 0 known
```

Four ways this tier reported a lie before it reported anything, all of them mine:

* **`0 batches, 0 failures` three times running.** The loader replaced the newline with
  `\0` and *then* compared the line, so every line compared empty and no batch was ever
  sent. The run that follows a failed compile executes the *old* binary, so it reported
  success: a green tier that had done nothing at all.
* **A false skip.** The reachability probe used `/dev/tcp`, which is a bash feature; under
  `sh` it answered "no listener" for three servers that were open. A skip that looks like
  a pass is worse than a failure.
* **The tier ran from the wrong directory.** `test/sqlserver/run.sh` sits two levels
  below the repo root, so `cd "$(dirname "$0")/.."` landed in `test/`, every path
  missed, and the tier said "no server reachable" about servers that were answering.
* **A fixed one-slot answer list.** `dat_sets_one` holds exactly one answer and drops the
  rest by design. Pointing a two-`SELECT` procedure at it made the procedure look
  one-answer. And the notice check read `db->lastInfo` after the exec, which is empty
  because `sql_tds_exec` moves the text onto the record it belongs to - the layer was
  right and the test was reading the wrong field.

The last of those is the point of `E`: it is the only test in the tree that has met a SQL
Server, so it is the only one that can tell whether a change to the TDS half of `dat_db.h`
changed anything on a wire. Servers are named in `SQLO_SQL_SERVERS` as `host:password`
pairs; with none reachable the tier says so and exits 0, having said that it skipped.

### What the live servers pinned down in the code

Six facts about a server or a library that no header could give, each asserted by the
tier:

* **Non-text types are copied into the grid as text, not bytes.** An `int` cell holds raw
  little-endian bytes, which renders as nothing at all, so a column of ids looks empty
  rather than wrong. The cell loop asks the library for text (`dbconvert(..., SYBCHAR,
  ...)`), which answers `-922337.2036` for money and a guid for `uniqueidentifier`.
* **Dates are formatted here, in ISO.** `dbconvert` to text is readable once but not
  sortable, not copyable back into a query, and dependent on the server's language.
  `tds_cell_date()` cracks the value with `dbanydatecrack` - which covers all six date
  types, from `smalldatetime` to `datetimeoffset` - and writes `1753-01-01 00:00:00.000`,
  with the fraction width of the column. `datetimeoffset` is the case the format cannot
  carry: the crack returns the wall-clock parts and drops the offset, and nothing else in
  dblib gives it back, so an offset column prints without one and says so in the source.
* **`NULL` and `''` are different and are drawn differently.** Both report
  `dbdatlen() == 0`, so a column that reads only length concludes they are the same.
  Asked a live server, `dbdata()` returns NULL for the NULL and a valid pointer for the
  empty string, and the fixture has a row of each to prove it.
* **`dbcoltype` reports one number for four types.** `char`, `varchar`, `nchar` and
  `nvarchar` all arrive as 47; `binary` and `varbinary` both as 45. So the `SYBVARCHAR`,
  `SYBNVARCHAR` and `SYBVARBINARY` cases in the mapping have never run against a real
  result set - they name constants this library does not report for a column. A grid
  header therefore says `char`, and no mapping can make it say `nvarchar`; the object tree
  does say `nvarchar`, because it asks the server (`TYPE_NAME`) instead of the library,
  and the tier asserts both answers so the limit stays a limit rather than becoming a
  forgotten bug.
* **The object tree branches on the server's major version.** `sys.databases`,
  `sys.objects` and `sys.columns` are 2005 names; on 2000 each answers "Invalid object
  name". The connection records the server's major version and the three catalogue queries
  branch. The version comes from `CONVERT(varchar, SERVERPROPERTY('ProductVersion'))`,
  because `SERVERPROPERTY` returns a `sql_variant` and dblib refuses to convert that on
  the client at all.
* **A notice at the end of a batch is attached to the last answer.** `RAISERROR (...) WITH
  NOWAIT` arrives while the last answer's pass is still open, and the pass that *is* an
  answer picks the text up before it is cleared. A pass that drops them shows the words in
  the protocol dump and nothing on screen.

One compile-time detail worth its own line, because it silently corrupts every date: dblib
has two spellings of the date-breakdown record and `MSDBLIB` picks which is visible. The
library fills January as 1; read through the other spelling's field names the fixture's
`1753-01-01` prints as **`1753-00-01`**. Measured by changing nothing but the define.
`dat_db.h` defines it before including the header.

## A read for speed: where the frame actually goes, and what the loops were never the problem

The standing question was whether the drawing code has a critical loop worth tightening.
The answer, measured rather than reasoned, is no. Inside a 1280x800 frame with a 17-row
answer on llvmpipe, most of the drawing time is spent inside `ng_gpu_flush` - the submit
and the rasteriser - and the program's own bookkeeping, the labels, the view model's
layout pass and the hover test together are a small fraction of a frame. Loop
micro-optimisation is not the lever, and it is not now the work.

The lever is **the shape of the batches**. Text is drawn in two passes - a multiply pass
with inverted coverage, an add pass with normal coverage - and that pair is exact coverage
compositing with no alpha channel; it cannot be merged because GL chooses a blend factor
from the source colour's *scalar* alpha, and a single premultiplied pass would give up the
per-channel sub-sampling that puts a stem a third of a pixel from where its neighbours
are. What did not have to stay is the *colour*: a glyph's colour already travels with the
glyph in the vertex, and breaking the batch every time the syntax colour changed bought
nothing. A coloured line went from a pair of batches per colour to a pair per line - a
call-count win, not a millisecond win.

Those three counters are pinned - `quads`, `draws`, `breaks` - because they are counts
and not timings: the same on every machine, under ASan, under TDS, under LTO. A change
that doubles the draw calls fails a tier instead of being noticed on someone's laptop.

**The lookup that scaled with the tree** is answered by a hash index built the first time
it is asked and rebuilt when the pool changes size: a node name resolves in one comparison
instead of a `strcmp` walk that grew with the tree. **What measuring did not earn**:
caching the view model's per-frame label measurement - the invalidation costs more than
the measuring at these numbers. **The repetition that measuring found**: `ng_text_draw` /
`ng_text_draw_rich`, the three dialog button layouts and the two connection-type control
labels are said once each now. The two similar blocks in `dat_db.h` were left alone - what
they share is two lines of preamble, and routing them through the driver dispatcher would
change what an in-memory connection is asked for `PRAGMA database_list`.

## Decided against, and what the battery reaches

Two things are not going to be built, and are written down so the next person does
not meet them as open questions.

*Word wrap* - nothing wraps, and two features exist because of it: the editor's
horizontal bar, and the minimap's unreadable-at-60-px blue. Leaving them as they are is
the decision, not an oversight: a query is read across, not down, and the bar and the
minimap are what an unwrapped document asks for instead of wrap.

*A display that changes scale while the window is open* - answered on Windows, where
`WM_DPICHANGED` reaches the callback and the atlas is rebaked, and missed on X11, where
no such event exists to answer. What stays true on all of them is that the scale is
re-read from the monitor every frame, so the framebuffer and the layout follow the
display; it is only the baked glyph atlas that cannot, so a window dragged between
monitors of different density keeps the glyphs it was opened with until it is opened
again. Rebaking 8 192 rows of coverage mid-frame is the part that will not be written.

**What the battery reaches.** CI (`.github/workflows/ci.yml`) runs `make test` on
Linux x64/arm64 and macOS x64/arm64 - the macOS jobs also link `sqlon-mac` and
`headless-mac` - and the two portable Python gates on Windows x64. The pixel session
(`make session`) runs on the dev box, where the llvmpipe baseline is meaningful;
the real-D3D11 pixel gate runs on the Windows VM (`.pi/skills/winvmsmoke`,
baseline `test/shots-win-d3d11.sha`). The TDS live tier (`make sqltest`) is opt-in
by design - it needs reachable SQL Server instances - so the battery that runs on
every commit never speaks to a SQL Server, and the live tier drives the FreeTDS
DB-Library backend against 2000, 2012 and 2025. The `.exe` is built, its resources
and its argument handling are read back from the binary, and its path comparison is
tested under wine (`make checkwin`); the database written out to a file is also
run as a Windows binary under wine, because a name that begins with a colon and a
name with an accent in it are questions only Windows answers the other way.

What wine still cannot see is the dialog - `GetSaveFileNameW` belongs to the
desktop, and its filter is the one thing about this feature a person has to click
once to believe. The name carried out of the explorer is in the same category: the
code is the same on all three systems and the `.exe` builds, but the drag is
asserted by a session run, and a Windows person has to hold the button and move
once to know it travels the way it does here.

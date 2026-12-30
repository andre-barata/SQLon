# libs/data — the database and SQL front end

`libdata.a` is the half of the program that knows SQL and files but draws
nothing: the keyword tables, the dialect-aware SQL front end (tokenizer,
colour runs, folding, batch splitting, intellisense context), the database
layer (connections, result sets, the object-explorer catalog, script
generation), and the saved-connections file. It is built from **one
translation unit** — `data.c` — the same shape as `libs/engine/engine.c`:
the file defines all five gates once and includes the five headers:

```
#define DAT_CONN_IMPL
#define DAT_DB_IMPL
#define DAT_KEYWORDS_IMPL
#define DAT_LINT_IMPL       /* the catalog rules walk dat_db.h's dat_obj */
#define DAT_SQL_IMPL
```

The layer's only dependency points down, into `libs/engine/` (`ng_common.h`,
`ng_config.h`) and onto its own `dat_platform.h`. Nothing here includes anything
from `src/` — the data library never sees the app.

## Modules

| header | provides | gate |
|---|---|---|
| `dat_keywords.h` | T-SQL and SQLite keyword/type/function tables and their accessors | `DAT_KEYWORDS_IMPL` |
| `dat_sql.h` | dialect-aware tokenizer, colour runs, folding, batch split (`GO`), intellisense context | `DAT_SQL_IMPL` |
| `dat_db.h` | `dat_db`: open/query/fetch for SQLite and (with `-DDAT_WITH_TDS`) Microsoft SQL Server - compatible with all of its versions, near 100% compatible - result sets, object-explorer catalog, script generation | `DAT_DB_IMPL` |
| `dat_conn.h` | the saved-connections list: parse, serialize, load/save, identity | `DAT_CONN_IMPL` |
| `dat_lint.h` | statement-level diagnostics for the editor: unterminated literals, unbalanced parens, unknown table/column against a loaded catalog | `DAT_LINT_IMPL` |
| `dat_platform.h` | the small filesystem the data layer needs: path spelling, the one UTF-8 file open, read/write, the config folder, recursive mkdir | none — always `static`, see below |

## Naming

Every file, function, type and macro defined here carries the `dat_` / `DAT_`
prefix, the same convention `libs/ui` (`ui_`) and `libs/engine` (`ng_`) follow:
files are `dat_<module>.h`, and the one TU that builds the archive is
`data.c` (engine.c on the engine side); the keyword tables are
`dat_kw_<dialect>` (keywords), `dat_typ_<dialect>` (type names) and
`dat_fn_<dialect>` (function names); everything else is the old `sqlo_`/`SQLO_`
name with the prefix swapped (`sqlo_db_open` -> `dat_db_open`,
`SQLO_ALIAS_MAX` -> `DAT_ALIAS_MAX`). The one exception is the `SQLO_CONFIG_DIR`
environment variable, which is a contract with the outside world (the test
scripts and the explorer set it) and keeps its name.

`sqlite3.h` is reached through the include path (`-isystem third_party/sqlite`
in the Makefile), not a relative path: this directory is not next to
`third_party/`, and a relative walk out of it would break on every move.

## The IMPL gate, and the one rule

Each gated header carries declarations in its always-visible section and the
definitions inside a `#ifdef DAT_<MODULE>_IMPL` block at the bottom — the
same shape the engine headers use, documented in `libs/engine/README.md`.
**Exactly one TU per binary may define a given gate.** `data.c` is that TU
for the archive: it defines all five gates once, and the application links
the archive and defines none of them; `test/sqlserver/sqlsrv_ours.c`, a
single-TU TDS driver that cannot use the archive (it is built for the SQLite
backend), defines all three it needs itself.

`dat_platform.h` is the deliberate exception, like `ng_common.h` on the engine side:
its functions are small static definitions, one copy per TU, no gate. It was
extracted from `src/host.h` for exactly this reason — `dat_conn.h` needs
`dat_file_read`/`dat_file_write`/`dat_config_dir`/`dat_dir_make`, and a
data header must not reach up into an app header for them. `src/host.h`
includes `dat_platform.h`, so the app and the data layer share the same
definitions and the UTF-8-at-one-boundary rule is documented in one place.

## What the layer owes the program

Two symbols are declared here and defined by whoever links the archive:

* `ng_now_ms()` — declared in `libs/engine/ng_config.h`, defined by the host
  layer (`src/host.h` under `SQLO_HOST_IMPL`) or by the test itself
  (`test/test_db.c`, `test/sqlserver/sqlsrv_ours.c` each write their own).
  The query timings in `dat_db.h` call it; the data layer does not own a clock.
* the SQLite and FreeTDS libraries — `sqlite3.c` / `-lsybdb` on the link line,
  as always.

Everything else is self-contained: an archive member is pulled in only when
something calls it, and no member defines anything the tests define
themselves, which is why `libdata.a` is safe on every test link line while
`libengine.a` is not (the engine tests compile their own gated copies).

## Build and link

```
make build/linux-x64/libdata.a
```

The application links it after the engine archive:

```
$(CC) $(CFLAGS) src/main_desktop.c build/linux-x64/sqlite3.o build/linux-x64/libengine.a build/linux-x64/libdata.a -o ...
```

The one test that needs a different copy of the member is `test_rows`, which
compiles `data.c` with its own `NG_MAX_RESULT_ROWS` cap: the Makefile builds
`build/data_rows.o` with that define and lists it ahead of the archive, which
then has no reason to pull its own member in.

The sanitizer build keeps its own copies (`build/asan_data.o` →
`build/asan_libdata.a`, compiled with `$(ASANF)`), so `make session-asan`
instruments the data layer like everything else it runs. The Windows build
cross compiles the same TU (`build/win_data.o`, plus `build/win_tds_data.o`
for the `-DDAT_WITH_TDS` link) and links it into the .exe exactly as the
Linux build links the archive.

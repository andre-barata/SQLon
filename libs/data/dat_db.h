/*
SQLon - dat_db.h
Database layer over the supported backends: DB_SQLITE (default, vendored
amalgamation) and DB_TSQL (SQL Server via FreeTDS DB-Library, -DDAT_WITH_TDS).
Explicit malloc/free, no threads, no async: the UI calls
dat_db_exec() synchronously and gets back an array of result sets. Single
header; the TSQL backend code is guarded by DAT_WITH_TDS.
*/
#ifndef DAT_DB_H
#define DAT_DB_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ng_common.h"
#include "dat_sql.h"      /* the batch separator scan cuts a script into sends */
#include "dat_conn.h"     /* DAT_CONNA_*: the auth mode means the same number here,
                             in the saved record and in the form */
#include "ng_config.h"

/* ---------------------------------------------------------------- model --- */
typedef enum { DB_NONE = 0, DB_SQLITE, DB_TSQL } dat_dbkind;

typedef struct {
    dat_dbkind kind;
    char title[NG_NAME_MAX];      /* shown in the explorer header        */
    char server[NG_NAME_MAX];     /* TSQL: host or host\instance         */
    char database[NG_NAME_MAX];   /* database name ("" = server default) */
    char user[NG_NAME_MAX];       /* TSQL: sql server authentication     */
    char password[NG_NAME_MAX];
    /* TSQL: DAT_CONNA_SQL carries the account above to the server; DAT_CONNA_WIN
       carries no credentials at all - the login is the operating system's own.
       The mode is its own field rather than a reading of `user`: a SQL Server
       login typed without a user name is still SQL Server authentication, and
       guessing the mode from an empty box turns that into a Windows login. */
    int  auth;                        /* DAT_CONNA_*                       */
    int  port;                      /* TSQL: 0 = default/lookup            */
    int  encrypt;                   /* TSQL: NG_ENC_*                    */
    char file[512];                 /* SQLite: file path ("" = memory)     */
    int  rowsLimit;                 /* rows fetched per result set         */
} dat_conninfo;

typedef struct dat_result {
    int ncols;
    char colName[NG_MAX_COLS][NG_NAME_MAX];
    char colType[NG_MAX_COLS][NG_NAME_MAX];
    int  nrows;
    char** cell;                    /* nrows*ncols; NULL entry = SQL NULL  */
    int  capacity;                  /* rows allocated                      */
    int  truncated;                 /* more rows existed on the server     */

    /* Paging window: pageFirst = index of the first row held, pageTotal = total
       rows (-1 if the engine would have to re-run the query to say, and it is not
       asked twice for an answer already counted). Both 0 = fetched whole, which the
       grid reads as "everything there is". */
    int  pageFirst, pageTotal;
    char* stmt;                     /* the statement this answer came from, so another
                                       window can be asked for. NULL = not re-askable. */

    int  rowsAffected;              /* for DML/DDL                         */
    int  affectedKnown;
    int  isError;
    int  errNumber, errLine, errState;
    char msg[NG_MSG_MAX];         /* server message or error text        */
    double elapsedMs;
    int  isResult;                  /* 1 = row set, 0 = command message    */
} dat_result;

/* object explorer node kinds */
typedef enum {
    OK_SERVER, OK_DATABASES, OK_DATABASE, OK_FOLDER, OK_SCHEMA, OK_SCHEMA_COLLECTION,
    OK_TABLES, OK_TABLE, OK_COLUMNS, OK_COLUMN, OK_KEYS, OK_KEY, OK_INDEXES, OK_INDEX,
    OK_CONSTRAINTS, OK_CONSTRAINT, OK_TRIGGERS, OK_TRIGGER, OK_VIEWS, OK_VIEW,
    OK_PROGRAMMABILITY, OK_PROCS, OK_PROC, OK_FUNCS, OK_FUNC, OK_TYPES, OK_TYPE,
    /* A saved but unopened connection: in the explorer (which is where connections
       are kept), not a node of any live tree. ui_off_index() maps a row of this
       kind to its saved record. */
    OK_OFFCONN,
    OK_KINDS
} dat_objkind;

enum { OKF_PRIMARY = 1, OKF_UNIQUE = 2, OKF_NULLABLE = 4, OKF_IDENTITY = 8, OKF_VIEW = 16,
       OKF_FOREIGN = 32 };

typedef struct dat_obj {
    dat_objkind kind;
    char name[NG_NAME_MAX];
    char schema[NG_NAME_MAX];     /* owning schema (tables/columns)      */
    char database[NG_NAME_MAX];   /* owning database (TSQL tables only): the [db]
                                     part of a fully qualified [db].[schema].[table] */
    char detail[NG_NAME_MAX];     /* "int, nullable", row counts, etc.   */
    char fqn[NG_NAME_MAX * 2];    /* fully qualified, for scripting      */
    int  flags;
    int  expanded, loaded;
    int  depth;
    /* Which live connection owns this node. The explorer holds several trees at
       once, so "open this node" cannot mean "ask the current connection". Inherited
       from the parent; the app sets it on a root, since only the app knows which
       slot a root sits in. */
    int  owner;
    struct dat_obj** child;
    int nchild, capChild;
} dat_obj;

typedef struct dat_db {
    dat_conninfo ci;
    int  kind;
    int  connected;
    void* impl;                     /* sqlite3* / DBPROCESS* / memory state */
    int  majorVersion;              /* TSQL: 8 = 2000, 11 = 2012, 17 = 2025; 0 = unknown */
    /* What the connection is actually encrypted with, not what was asked for
       (different question): -1 = server would not say, 0 = not encrypted, 1 =
       encrypted. A 2000 server reports every level satisfied but carries the wire
       in the clear. */
    int  encryptedOn;
    /* TSQL: the explorer also shows the databases the server marks as system
       ones. View state of this open connection, not a fact about the server:
       a reconnect starts from a zeroed dat_db, so they hide again. */
    int  showSysDbs;
    char lastErr[NG_MSG_MAX];
    char lastInfo[NG_MSG_MAX];    /* severity <= 10: not an error */
    /* The database a `USE` statement last switched this connection to, empty when
       no USE has succeeded (the server's default is what ci.database says, or
       nothing). View state of this open connection: dat_db_open zeroes it, and a
       USE that the engine refused leaves the old name standing. The toolbar reads
       it to say which database is current, not only which server. */
    char curDb[NG_NAME_MAX];
    /* Where a client/protocol error (tds_errhandler) goes: a callback the app sets
       on a live connection so the sentence lands in the Messages pane beside the
       server's own errors. NULL keeps the old behaviour - stderr only. */
    void (*cliErrFn)(void* ctx, const char* text);
    void* cliErrCtx;
} dat_db;

/* -------------------------------------------------------------- helpers --- */
/* How a connection is named; one function writes the sentence every site that
   names a connection reads (tree root, window title, later the toolbar), so no
   place can say something different about one connection. The word before the
   bracket is the dialect (what the editor expects to be typed); the word inside
   is the human distinguisher:
   * a file: its name, not its whole path (paths belong to the Connect dialog and
     tabs; the tree panel is ~300 px wide and a path is not).
   * a server: the address exactly as typed (host or host\instance).
   * no file: "memory" - the same thing to the engine, a different thing to a
     person reading the tree. */
void dat_conn_title(const dat_conninfo* ci, char* out, int n);
/* Whether a SQLite name is a file the OS can be pointed at: URI names
   (`file:orders.db?mode=ro`) and anything starting with a colon are not paths.
   Lives here beside the other
   name-shaping helpers; a picker handed a non-path gets a string it cannot parse,
   and on Windows GetOpenFileNameW reads a leading colon as an alternate-data-stream
   name: the dialog errors or never appears. */
int dat_conn_is_file(const char* name);
/* Name to seed a form's file picker with: the name when it names a file, nothing
   otherwise ("start where the shell starts"). A picker that refuses its seed looks
   broken; the box's contents are safe either way - a picked name replaces them. */
int dat_conn_seed(const char* name, char* out, int n);
void dat_conninfo_default(dat_conninfo* ci);
/* Sentence about the encryption of a connection just made. Takes both numbers
 * (request and negotiated) because the dialog's request and the server's answer
 * do not map one-for-one: `request` encrypts only the login packet, which shows
 * as a TLS handshake on the wire (220/216 lines counted in test/sqlserver) while
 * sys.dm_exec_connections still answers FALSE - "encrypted" would cover only half
 * of it. A 2000 server reports nothing (the view is missing), so negotiated is -1
 * and the sentence says so instead of guessing. In the language layer so the
 * SQLite suite can assert the words and the SQL Server tier build them from real
 * numbers. */
void dat_enc_sentence(int asked, int negotiated, char* out, int n);
int dat_db_dialect(const dat_db* db);
/* Zero the result array before the first exec and release with dat_results_free()
   after each exec; dat_result_reset() frees what the record holds, so it must never
   see uninitialised memory. These are for fixed scratch records, not batches - an
   execution hands over a dat_setlist. */
void dat_results_init(dat_result* r, int n);
void dat_result_reset(dat_result* r);
/* only the first nrows*ncols cells are ever written, so that is all we may free
   (capacity is the allocated row count and its tail is uninitialised). */
void dat_result_free(dat_result* r);
/* Release the rows but keep what the record says about itself - its columns, its
   window, the statement it came from. This is what asking for another page means. */
void dat_result_rows_reset(dat_result* r);
void dat_results_free(dat_result* r, int n);
const char* dat_result_cell(const dat_result* r, int row, int col);
/* The answers to one batch, in a growable list: a batch is as
   long as the person wrote it, so its answer list grows too. What it refuses is
   memory: when dat_sets_room() says no, the executor marks the batch `stopped`
   and the caller prints which statement never ran. */
typedef struct {
    dat_result* r;
    int n;          /* answers held so far              */
    int cap;        /* slots allocated                  */
    int fixed;      /* the slots belong to the caller (dat_sets_one): no growing */
    int stopped;    /* the batch was cut short: no room for the next answer       */
} dat_setlist;
void dat_sets_init(dat_setlist* s);
/* One answer in a caller-owned record, for the queries this program runs on its
   own behalf (explorer catalog, column list) where a second answer cannot exist.
   The caller keeps the record; the list never frees it. */
void dat_sets_one(dat_setlist* s, dat_result* one);
/* room for one more answer. 0 means the batch cannot go on, and naming why is the
   caller's job: a fixed list is full, or the allocation for a bigger one was refused. */
int dat_sets_room(dat_setlist* s);
/* the next answer, zeroed and ready to fill; NULL when there is no room, with
   `stopped` left set so the batch admits where it ended */
dat_result* dat_sets_next(dat_setlist* s);
/* First record in the batch that answered with rows. A batch opening with `USE`
   or `SET` puts records in front of the one wanted; picking an index would be
   guessing at the batch's shape. */
dat_result* dat_sets_answer(dat_setlist* s);
/* Release the answers and keep the slots: the buffer a batch is built in is reused
   by the next one. Safe on a zeroed list, which is what a static one starts as. */
void dat_sets_clear(dat_setlist* s);
void dat_sets_free(dat_setlist* s);

/* "Msg 208, Level 16, State 1, Line 1: ...". The engine counts lines from the
   text it was handed (maybe a selection), so add back the line that text starts
   on. Returns a 0-based line, or -1 when the message carries no position - the
   usual case for SQLite (`near "FROMM": syntax error` leaves the reader to find
   it). */
int dat_db_msg_line(const char* msg, int baseLine);
/* How many line breaks a piece of the script holds. */
int sql_newlines(const char* s, size_t from, size_t to);
/* Move one batch's records from that batch's line numbers to the script's. An
   engine numbers lines from the start of what it was sent (what a real server
   does, and what the messages pane prints), but gutter marks and click-to-jump
   must land on script lines, so the record carries the script's line. Backends
   that name the line only in message text (TDS) get it parsed back out: the text
   keeps the server's number, the record the script's. */
void sql_batch_lines(dat_setlist* s, int first, int lineBase);
int dat_result_is_null(const dat_result* r, int row, int col);
/* the per-row text the executors hand to add_row: NULL means SQL NULL */
void dat_vals_free(char** vals, int n);
/* Append one row (values: NULL = SQL NULL), growing the cell array in blocks.
   Returns 0 when the row did not fit, so the caller says "there was more" instead
   of drawing a row that was never stored. */
int dat_result_add_row(dat_result* r, char** values, int n);
/* identifier quoting per dialect */
void dat_quote_ident(ng_str* out, const char* name, int dialect);
/* case-insensitive name compare for sorting the explorer */
int dat_obj_cmp(const void* a, const void* b);
/* The script-case setting (Options -> Default script case), applied in place to
   a script the app generated. Every form preserves the length, so the buffer is
   rewritten byte for byte over itself. The walk, in the order it meets things:
   - a string literal '..' is copied verbatim, its doubled '' included: a
     literal is data the script carries, not wording the setting speaks about;
   - a quoted identifier - [..] or ".." - holds identifiers: its words take the
     identifier forms, the delimiters and the doubled ones inside stay put;
   - a -- comment runs to the end of its line verbatim, like a literal;
   - a _word_-shaped template placeholder (_table_name_ and friends: leading and
     trailing underscore, lowercase inside) is left alone - it is the template's
     own slot name, not part of the script;
   - a SQL keyword of the script's dialect takes the keyword forms: upper and
     lower whole, Pascal capitalising the first letter and lowercasing the rest,
     camel lowercasing the whole word (the setting's own example);
   - any other word is an identifier, split on its underscores: Pascal cased the
     first segment's first letter and camel lowercases it while capitalising each
     later segment's first, and the rest of every segment keeps the letters it was
     written with - the underscores themselves are never touched, so
     customer_customer_demo stays three segments under every form. */
enum { SQL_CASE_LOWER = 0, SQL_CASE_UPPER, SQL_CASE_PASCAL, SQL_CASE_CAMEL };
void dat_sql_case(ng_str* q, int scase, int dialect);
dat_obj* dat_obj_new(dat_objkind kind, const char* name, const char* schema);
dat_obj* dat_obj_add(dat_obj* parent, dat_objkind kind, const char* name, const char* schema);
void dat_obj_free(dat_obj* o);
void dat_obj_sort_children(dat_obj* o);
/* add a standard folder set under a database node */
void dat_obj_add_db_folders(dat_obj* dbNode);
int dat_obj_find_folder(dat_obj* dbNode, dat_objkind kind);
/* ------------------------------------------------------- SQLite backend --- */
#ifdef DAT_WITH_SQLITE
/* Reached through the include path (-Ithird_party/sqlite in the Makefile), not a
   relative path: this header lives in libs/data/ now. */
#include "sqlite3.h"

/* ------------------------------------------------------ paging a window --- */
/* A grid draws only the rows in front of it; a table can hold millions. A window is
   0.3 ms and 21k allocations however big the table is (numbers from a row benchmark,
   since removed).

   SQLite takes a SELECT anywhere a table name does, so a row set can be wrapped and
   given LIMIT/OFFSET. What will not wrap (a PRAGMA, `INSERT ... RETURNING`) cannot
   be paged either, and the engine's own refusal to prepare the wrapper is what says
   so - no parser of mine needed.

   Cost, named: the statement runs again for every page (0.3 ms for the first page of
   a two-million-row table, 9.5 ms for a page 2M rows in, 503 ms when ordered by an
   unindexed column because the sort is redone). Two windows of one answer can also
   disagree if the query is unstable under concurrent writes or non-deterministic -
   a row can appear on two pages or none - which is why the row count is said as a
   snapshot. Same bargain every OFFSET/FETCH browser strikes. */

/* the statement's own text, without the ';' and whitespace that end it: a wrapper
   inherits the semicolon as a syntax error */
char* sql_stmt_text(const char* start, const char* end);
/* Ask for the same answer, one window of it. sortCol is the output column to order
   by, by position (an answer can name two columns the same thing, and an ordinal
   cannot be ambiguous); -1 leaves the answer in whatever order it came. */
char* sql_page_sql(const char* stmt, int first, int count, int sortCol, int desc);
/* How many rows the answer really has, or -1 when saying so would need a query the
   engine refuses. Only asked when a page came back full, which is the one case where
   "and there is more" needs a number attached to it. */
#ifdef DAT_WITH_SQLITE
int sql_sqlite_count(sqlite3* h, const char* stmt);
#endif

/* Read an open statement's columns and up to `limit` rows into the record (used by
   both the executor and the pager). Non-obvious rules: the column type must be
   inspected before the text is asked for (converting a blob to text invalidates the
   blob accessors), a blob is shown as hex (no honest way to put one in a text cell),
   and a row that does not fit is refused rather than written past the array. */
void sql_sqlite_read(sqlite3* h, sqlite3_stmt* st, dat_result* r, int limit);
int sql_sqlite_exec(dat_db* db, const char* sql, dat_setlist* out);
int sql_sqlite_catalog(dat_db* db, dat_obj* root);
/* list the children of one explorer node */
int sql_sqlite_expand(dat_db* db, dat_obj* node);
#endif /* DAT_WITH_SQLITE */

/* ------------------------------------------------------------ TSQL ------ */
#ifdef DAT_WITH_TDS
/* Microsoft's dblib, in both senses. This define picks which of the library's two
   spellings of the date-breakdown record is visible; both name the same slots
   differently - the library fills January as 1, which the Sybase naming calls
   "0 - 11". Compiled without MSDBLIB and read through those names, the fixture's
   1753-01-01 comes out as "1753-00-01" - measured on a live server with nothing but
   the define changed; every date printed would be a month early. */
#ifndef MSDBLIB
#define MSDBLIB
#endif
#if defined(__APPLE__)
/* macOS: the app TUs that reach here have already pulled in <objc/objc.h> -
   RGFW's Cocoa backend includes <AppKit/AppKit.h>, which typedefs BOOL as
   signed char. sybdb.h:152 then typedefs BOOL as int unconditionally (its
   one escape hatch is the _WINDEF_/_WINDEF_H/DOS32X guard on the line above
   it, written for the platforms that already define BOOL), and clang makes
   the second typedef a hard error: release run 50690510373, both mac arches,
   src/main_desktop.c -> ui.h -> here. Undefining BOOL first is impossible
   (a typedef, not a macro), and defining it as int before objc.h would flip
   every ObjC signature in the TU - Apple's BOOL is signed char and RGFW's
   objc_msgSend_bool cast reads the low 8 bits of a return value. So: pull
   objc.h in here first - a no-op where Cocoa already did (include-guarded),
   and a guarantee of exactly one BOOL (signed char) where it has not - then
   set _WINDEF_H so sybdb.h skips its own typedef, and undef it right after
   the FreeTDS includes so no other header ever sees it. Inert for this repo:
   no FreeTDS function called here takes or returns a BOOL (the dbdead /
   dbcolbrowse family uses DBBOOL, its own unsigned char), and the DBCOL /
   DBCOL2 structs' BOOL fields are never touched. Non-Apple platforms never
   enter this branch. */
#include <objc/objc.h>
#define _WINDEF_H
#endif
#include <sybfront.h>
#include <sybdb.h>
#include <syberror.h>
#if defined(__APPLE__)
#undef _WINDEF_H
#endif
/* the one-shot tdsInit guard in dat_db_open: dbinit() must run exactly once
   per process even when the database-list worker (src/ui_conn.h) and a Connect
   press reach dat_db_open together - the same C11 atomics the worker's own
   handover flag uses */
#include <stdatomic.h>

/* FreeTDS routes server messages to one process-wide handler. Severity separates
   informational messages ("(1 row affected)") from real errors, and an info message
   must not mark a good result set as an error.

   The handler's return value is an action code, not a success flag: EX_TIGHT (1) and
   anything >= EX_RBOUND (5) make libsybdb call exit(1) - measured. EX_TOSS (2) means
   "note the message, carry on", which is what a UI wants: the failure still shows up
   in the return code of dbsqlexec()/dbopen() and lands in a result record. */
#define DAT_TDS_EX_TOSS 2
int tds_msghandler(DBPROCESS* hp, DBINT msgno, int msgstate, int severity, char* msgtext, char* srvname, char* proc, int line);
/* connection level failures (socket, login, TDS protocol): reported on stderr
   because they arrive outside a query and have no result record to live in */
int tds_errhandler(DBPROCESS* hp, int severity, int dberr, int oserr, char* dberrstr, char* oserrstr);
/* dbcoltype() returns a numeric SYB type, not a display name, so the grid's type
   column is mapped here. Measured against three live servers (2000, 2012, 2025 -
   `make sqltest`), same numbers on all three and under every protocol 7.0-7.4:

   * char/varchar/nchar/nvarchar all arrive as 47, binary/varbinary both as 45. The
     SYBVARCHAR (39), SYBNVARCHAR (103) and SYBVARBINARY (37) cases below are
     unreachable from a real result set. A grid header cannot say "nvarchar" because
     dblib does not know it; the object tree can, via TYPE_NAME(c.user_type_id) - a
     different question asked of a different party.
   * 36 (uniqueidentifier) and 98 (sql_variant) have no dblib enum constant, so they
     are written as numbers; a SYBUNIQUEIDENTIFIER label would not compile, and
     leaving them out printed an empty type cell. */
const char* tds_typename(int type);
/* A date or time cell as text. These types travel as bytes (datetime as two 32-bit
   counts, datetime2 as a packed integer), so a cell built by copying bytes holds
   control characters rather than a date.

   Written by hand rather than via dbconvert(SYBCHAR), which answers "Jan  1 1753
   12:00:00:000AM": not sortable, not copyable back into a query, and language-
   dependent. ISO 8601 at the column's precision: no fraction for smalldatetime
   (its tick is a minute), three digits for datetime (3.33 ms), seven for datetime2
   and time.

   datetimeoffset is the exception: dbanydatecrack drops the offset and nothing else
   in dblib returns it, so an offset column prints without one. Cheaper than inventing
   a "+00:00" that was never on the wire. */
int tds_cell_date(int type, DBPROCESS* hp, const void* src, char* out, int outSz);
int sql_tds_exec(dat_db* db, const char* sql, dat_setlist* out);
/* object explorer: databases under the server */
int sql_tds_catalog(dat_db* db, dat_obj* root);
/* returns the index of a folder child, creating it the first time */
int tds_folder(dat_obj* node, dat_objkind kind, const char* name);
/* object explorer: the folders under a database, and the columns under a table */
int sql_tds_expand(dat_db* db, dat_obj* node);
#endif /* DAT_WITH_TDS */

/* Re-point the driver at wherever this connection's record lives now.

 * dat_db_open hands dblib a pointer to the dat_db (`dbsetuserdata`) so the message
 * and error handlers can find the connection. That pointer is a promise about the
 * address: copy the struct (which opening into a slot does, and so does closing a
 * slot and shifting later ones down) and the driver keeps the old address; the
 * handlers then write through it, with the crash surfacing later in whatever
 * occupies that slot.
 *
 * Call after every assignment of a dat_db, not just after the open. */
void dat_db_own(dat_db* db);
/* ------------------------------------------------------------- facade --- */
/* Replace one answer's rows with another window onto its statement. Returns 0 when
   that answer cannot be re-asked (statement shape/backend will not take a window, or
   the statement no longer prepares) and the caller keeps the rows it has - a page
   that is old beats a page that is wrong, and an empty grid beats both.

   Two windows are two runs of the answer, so an unstable answer (concurrent writes,
   random()) can show a row twice or hide it; the status-bar count is a snapshot of
   the moment the answer was first asked. */
int dat_db_page(dat_db* db, dat_result* r, int first, int count, int sortCol, int desc);
/* Extend an answer by one more window, appended below the rows already held - the
   shape a grid needs when a finger drags the scroll bar to the bottom. The rows in
   hand keep their places, so printed row numbers stay true while the answer grows
   beneath them (sliding a window under the scroll bar would renumber every row on
   screen).

   `sortCol`/`desc` must be the order the rows in hand are already in, or the
   appended page arrives in a different order and the grid shows an interleaved
   nothing.

   Returns 0 when nothing arrived (answer ended, or the statement no longer
   prepares); the rows held are left alone either way. */
int dat_db_more(dat_db* db, dat_result* r, int sortCol, int desc);
/* The one thing FreeTDS cannot be told through dblib.
 *
 * dblib has no login option for the TLS protocol floor: `dbsetlname` with
 * DBSETENCRYPTION asks *whether* to encrypt, nothing more (src/dblib/dblib.c
 * handles exactly one encryption case). Whether the handshake may use TLS 1.1/1.0
 * is set by FreeTDS' OpenSSL layer (SSL_OP_NO_TLSv1 | SSL_OP_NO_TLSv1_1 unless
 * freetds.conf says otherwise) and by OpenSSL 3.x's default security level. Two
 * independent floors, so two settings are needed - measured: with only `enable tls
 * v1.1 = yes` a 2012 instance still failed the handshake; with both it connects
 * and reports the session encrypted.
 *
 * In practice: a SQL Server 2012 with no TLS 1.2 update closes the socket
 * mid-handshake and dblib reports 20017 "Unexpected EOF from the server", which
 * misleadingly blames the server name and port. The Linux build never sees this
 * (FreeTDS there uses GnuTLS, which sets no such
 * floor).
 *
 * The cipher list is deliberately narrow: `@SECLEVEL=0` lets the older protocol
 * through (`ALL` would take any cipher at any strength); the ECDHE+AES pair below
 * was measured working on 2012 and 2025 alike, keeping forward secrecy and AES.
 *
 * The file is written into the program's own configuration directory and pointed at
 * with FREETDSCONF - but only if the user has not set that variable (someone who
 * maintains a freetds.conf by hand knows more about their network). The directory
 * is passed in so the live SQL Server tier exercises this same code path. */
static const char dat_tds_conf[] =
    "# Written by SQLon. Edit it if you know your servers better than this.\n"
    "#\n"
    "# A server with no TLS 1.2 update (SQL Server 2012, for one) drops the handshake\n"
    "# and says nothing useful. Two floors have to come down for it: FreeTDS' own\n"
    "# protocol floor, and OpenSSL's default security level, which refuses the older\n"
    "# suites again on its own.\n"
    "#\n"
    "# How far each line reaches depends on which TLS library the linked FreeTDS was\n"
    "# built against, and the two builds this project ships are not the same:\n"
    "#   the Windows binary links FreeTDS 1.6 with OpenSSL, where writing this file\n"
    "#     took 2012 from `opened=0` to `opened=1` (measured);\n"
    "#   the Linux build uses the distribution's FreeTDS 1.5.5, which links GnuTLS and\n"
    "#     answers `UNRECOGNIZED option 'enable tls v1.1' ... ignoring` for the first\n"
    "#     line below, and whose dump prints `Keeping ciphersuite` lines that do not\n"
    "#     change between two different `openssl ciphers` values.\n"
    "# So on Linux these lines are not doing the work the Windows build needs them for;\n"
    "# what is actually negotiated is read off the server (`sys.dm_exec_connections`)\n"
    "# and the dump's `Selected cipher suite` line rather than assumed from this file.\n"
    "[global]\n"
    "\tenable tls v1.1 = yes\n"
    "\topenssl ciphers = ECDHE+AES256:ECDHE+AES128:@SECLEVEL=0\n";

/* Writing it and pointing FreeTDS at it is host-layer work - see
 * sqlo_tds_conf_prepare in host.h, which takes these words. */

int dat_db_open(dat_db* db, const dat_conninfo* ci, char* err, int errSz);
void dat_db_close(dat_db* db);
/* Hand one batch to the engine. This is the whole of the backend dispatch, and it
   takes one batch rather than one script: see dat_db_exec. */
int sql_exec_batch(dat_db* db, const char* sql, dat_setlist* out);
/* Send one batch, finishing the person's unterminated statements first. GO says
   where a send ends; this says where a statement inside a send ends (rule in
   dat_sql.h): a line starting with a word that can only begin a statement, after
   something a statement can end with, outside brackets and outside a BEGIN ... END
   compound. What is inserted is a ';' in the text sent - never in the editor,
   the file, or the message. If nothing can be inferred the batch goes out byte
   for byte as written. */
int sql_send_batch(dat_db* db, const char* text, dat_setlist* out);
/* Run one or more statements, honouring the batch separator. Returns the number of
   result/message records, or -1 if the connection is unusable; errors are reported
   in the records. GO is where one send ends and another begins, and so is a line
   whose first word is USE - the USE ends its batch as if a GO followed it and the
   next line starts fresh (dat_sql_scan_exec_next; the typing of the word is not
   asked, `use db` and `USE [db]` cut the same). A script with
   separators is sent more than once and all batches' answers arrive in the same
   list (what the result tabs and messages pane are built for).

   Three things a split owes:
   - **line numbers:** the engine numbers lines from the start of what it was given;
     the batch's place in the script is added on the way out, so gutter marks and
     click-to-jump land on lines the person can see.
   - **the refusal:** a `GO 0` or `GO 99999` is reported in the messages, on the
     asking line.
   - **the boundary is also where an error stops:** each executor stops its own
     batch on an error it cannot go on from; the next batch is still sent. */
int dat_db_exec(dat_db* db, const char* sql, dat_setlist* out);
/* The database a batch of text points USE at, or 0 when no line of it begins
   with USE. The reading is the one the split makes: a line whose first word is
   USE (either case), the name after it bare or bracketed or quoted - `use db`,
   `USE [My Db]`, `use "db"` all name db / My Db. When several USE lines are in
   one batch the last one wins - that is the one that ends the batch. Lives here
   so dat_db_exec (the new current database) and the tests ask one question. */
int dat_db_use_name(const char* text, char* out, int outSz);
/* The USE statement a database switch is sent as: `USE [name]`, a closing bracket
   inside the name doubled - the one spelling the toolbar's pick (ui_db_use) and
   the connect-time guarantee (dat_db_land) both go through, so the batch a switch
   carries cannot drift between the two doors. A name that cannot be bracketed
   whole leaves `out` empty rather than cut in the middle of it. */
void dat_db_use_sql(const char* name, char* out, int outSz);
/* The database a connect named is the database the session ends in. The login
   packet carried the name and dbuse re-asked it, but a server that honours
   neither would leave the session somewhere else while the dialog, the record
   and the toolbar say the asked name. Called right after the connection's own
   DB_NAME() answer: when the two differ, USE [name] runs as its own batch - the
   same executor and the same spelling as the toolbar's pick - and dat_db_exec
   reads the new curDb. A refusal is a failure of the connect: -1 with the
   server's words in `err`, never a silent stay in the old database. 0 when
   there is nothing to do or the switch worked. */
int dat_db_land(dat_db* db, const char* dbname, char* err, int errSz);
/* Fill the top level of the object explorer. */
int dat_db_catalog(dat_db* db, dat_obj* root);
/* The system flag as the catalogue query derives it from the number the server
   assigned the database (dbid / database_id 1..4, on either generation).
   A function of its own so the rule is one place - and testable without a
   server to ask - while the server, not a name list here, decides what counts
   as a system database. */
int dat_db_row_is_system(const char* sysFlag);
/* Load the children of one explorer node (already loaded nodes are kept). */
int dat_db_expand(dat_db* db, dat_obj* node);
/* "SELECT TOP n ..." / "LIMIT n" helper for the tree's generated queries.
 * TSQL brackets every part it is given (dat_quote_ident does it, doubling an
 * embedded ]) and joins the parts it knows with dots, so a node that carries a
 * database and a schema reads [db].[schema].[table]; a part that is empty is
 * skipped rather than bracketed as "[]". SQLite keeps the bare name: its tree
 * carries no schema worth spelling out. */
void dat_db_sql_select_top(ng_str* out, const char* database, const char* schema, const char* table, int dialect, int top);
/* "Script Table as" - what SSMS puts in a new query window.
 *
 * The fill-in prompts are deliberate: the console does not know what value belongs
 * in the row, and inventing one would be a guess wearing the face of an answer.
 * What is ours is the prompt's spelling. SSMS writes <PersonId,int,> (brackets
 * around the word rather than part of it). Here the placeholder is one word -
 * _PersonId_int_ - because `_` is a word character by the editor's rule
 * (ng_word_is), so the whole prompt is one double-click and one paste over it.
 * That is also why a type is spelled with underscores where it has punctuation:
 * `nvarchar(50)` would stop the selection at the bracket and leave the half behind.
 */
enum { SQL_SCRIPT_SELECT, SQL_SCRIPT_INSERT, SQL_SCRIPT_UPDATE, SQL_SCRIPT_DELETE,
       SQL_SCRIPT_TOP100, SQL_SCRIPT_ALL };

/* Write one fill-in prompt. Every character is a word character, so the whole thing
   is one selection; punctuation arriving in a name or type (a bracketed length, a
   comma, a space) becomes one underscore rather than being dropped - `nvarchar(50),
   null` reads as nvarchar_50_null. Consecutive underscores collapse: `_nvarchar__50_`
   would be the same word with a gap the eye reads as a break. */
void sql_placeholder(ng_str* out, const char* name, const char* type);
/* one prompt for a thing the console does not know the name of, spelled by hand here
   so the templates below can be read as the statements they generate */
#define SQL_PH_TABLE "_table_"
#define SQL_PH_COL   "_column_"
#define SQL_PH_TYPE  "_type_"
#define SQL_PH_VAL   "_value_"
/* The object's own name, for the shapes Programmability offers: a procedure or a
   function is named by the person who writes it, so the name is a prompt like any
   other - one word, underscored, the way sql_placeholder spells them. */
#define SQL_PH_NAME  "_name_"

/* The templates the explorer offers from the Tables folder itself, where there is no
   table to take a name from: the table's own name is a prompt like any other, and the
   statement is a shape to fill in rather than a statement about an object.
   The two shapes Programmability offers join the same family: a stored procedure and
   a scalar user-defined function, each SQL Server 2000-compatible and each with its
   name still a prompt.

   These names are deliberately not quoted: dat_quote_ident would wrap them back in
   brackets (the exact thing the underscore spelling was chosen to stop), and quoting
   a prompt claims the console chose a name. */
enum { SQL_TMPL_CREATE, SQL_TMPL_UPDATE, SQL_TMPL_DROP,
       SQL_TMPL_PROC, SQL_TMPL_FUNC };

void dat_db_sql_template(ng_str* out, int kind);
/* The shape that stands in for a definition the server would not give (see
   dat_db_object_definition): one explanatory comment line over the fresh CREATE
   shape, so the window says why it is not the object's own text. */
void dat_db_sql_modify_fallback(ng_str* out, int kind);
const dat_obj* dat_script_cols(const dat_obj* t);
void dat_script_target(ng_str* out, const dat_obj* t, int dialect);
void dat_db_sql_script_as(ng_str* out, const dat_obj* t, int kind, int dialect);
/* CREATE TABLE script for a table node (columns must be loaded): the table's
   own target - [db].[schema].[table] on SQL Server, the bare [schema].[name]
   on SQLite - with no USE batch over the head, the way the folder's template
   carries none, and one column line per catalogue column: the type with its
   size over the column's own nullability. */
void dat_db_sql_create(ng_str* out, const dat_obj* t, int dialect);
/* The ALTER shape for a table node: the table's name under ALTER TABLE - a GO
   after it on SQL Server, the batch the change is read in - over one commented
   statement per current column, for the person to uncomment and edit into the
   ALTER they want: an ALTER COLUMN line on SQL Server, and on SQLite - which
   has no ALTER COLUMN - a DROP COLUMN followed by an ADD COLUMN per column,
   under one header saying so (see the definition's comment). */
void dat_db_sql_alter_table(ng_str* out, const dat_obj* t, int dialect);
/* The column's type without the catalogue's trailing note (", null", ", not
   null", ", PK"): the note is a fact the column's own flag carries and the
   script builders read, not part of the column's spelling. */
void dat_col_type(ng_str* out, const dat_obj* c);
/* The same type, spelled into a fixed buffer instead of an ng_str: the tree's
   paint path carries no allocator, and the row painter needs the type as a
   string it can measure and draw. The node's detail stays the authoritative
   text for the scripts - this reads it, it does not replace it. */
void dat_col_type_into(char* buf, size_t n, const dat_obj* c);
/* The size suffix a catalogue type carries in its own spelling: the character
   and binary families read their length - "(50)" - decimal its precision and
   scale - "(10,2)" - and every other type takes none, so the detail reads
   "varchar(50), not null" for the ones that have a size to say and "int, not
   null" for the rest. The lengths arrive from the catalogue itself -
   syscolumns.length on 2000, sys.columns.max_length on 2005 and after - which
   counts BYTES for the n* types, so the helper halves them for nchar and
   nvarchar: nvarchar(50) is read as 100 bytes and says (50), never (100).
   'Precision' and 'Scale' carry the decimals; a length of 0 or less - the MAX
   types answer -1 - takes no suffix. */
void dat_col_size(char* buf, size_t n, const char* type,
                  long maxlen, long precision, long scale);
/* The shape that stands in when a view's definition cannot be fetched (see
   dat_db_object_definition): one explanatory comment line over a fresh ALTER
   VIEW shape, the way the Modify door's fallback stands a fresh CREATE over a
   procedure. */
void dat_db_sql_view_alter_fallback(ng_str* out, const dat_obj* t, int dialect);
/* The definition text a stored procedure, function, or view carries - on SQL
   Server asked for with one synchronous batch that switches into the object's
   database and back: USE [db], EXEC sp_helptext '[db].[schema].[name]',
   USE [the database the connection was in]. The name carries the database part
   - the node's own, or the connection's current database when the node carries
   none - because sp_helptext answers only names that resolve in the session's
   current database, and it says so by answering nothing. The batch rides the
   session's place so the fetch never misses; on SQLite the view's sql cell from
   sqlite_master, the whole of it in one cell.

   sp_helptext is the door both generations
   answer: it splits the module into chunks of about 255 characters, one row each.
   The chunks, not the cell, are what travels - every row of the
   answer is concatenated into `out`, and the chunks carry the text's own newlines,
   so the concatenation is the definition with nothing added.

   The identifiers are quoted the way tds_oid_ident quotes them for the column
   query - dat_quote_ident's brackets, the embedded quotes doubled for the string
   literal - so a name with a quote or a bracket in it cannot break the statement.

   What is written is an ALTER script, not the CREATE the server carries: the
   leading CREATE token is rewritten to ALTER (dat_db_create_to_alter, either
   case, and CREATE VIEW rides the same rewrite), and a text that leads with no
   CREATE word at all - an encrypted module's "no statement available", a server
   that answers without the header - gets a synthesized ALTER
   PROCEDURE|FUNCTION|VIEW [schema].[name] + AS over its head. Modify is the door
   that asks, and an ALTER script is what a Modify window wants to run.

   Answers 1 when the server returned text and wrote it into `out`, and 0 when it
   returned nothing to give - no permission, an object the catalogue cannot see,
   or a SQLite node that is not a view (SQLite keeps no stored procedures, and a
   table carries no definition text). The caller falls back to
   dat_db_sql_modify_fallback for procedures and functions and to
   dat_db_sql_view_alter_fallback for views when it gets 0. */
/* The head rewrite Modify needs: where a whole CREATE word leads `text` (either
   case, whitespace after it - CREATE alone or CREATEx are no header), writes the
   text's leading whitespace, ALTER, and the text from after the word into `out`,
   and answers 1; where no such word leads, writes nothing and answers 0, and the
   caller synthesizes the header. Only the head is read: a CREATE inside the body
   is the body's, not the header's. */
int dat_db_create_to_alter(ng_str* out, const char* text);
int dat_db_object_definition(dat_db* db, const dat_obj* o, ng_str* out);

/* The leading run of digits of a server version string: "8.00.2039" -> 8,
   "17.0.1000.7" -> 17. The string arrives from the server, so a long digit run
   is possible (a broken or hostile one): past a million the number means
   nothing to the catalogue branches - every one of them reads it as "older than
   9" versus "newer" - so the parse stops there rather than overflows the int,
   which is UB and in practice wraps to a value that flips the dialect. */
NG_MAYBE_UNUSED static int dat_ver_major(const char* v) {
    int n = 0;
    while (v && *v >= '0' && *v <= '9') {
        if (n > 1000000) break;
        n = n * 10 + (*v++ - '0');
    }
    return n;
}

/* ---- impl ----
   Definitions in one gated block: exactly one TU per binary defines DAT_DB_IMPL
   before including this header (see libs/data/README.md); elsewhere these are
   prototypes only and libdata.a answers the calls. */
#ifdef DAT_DB_IMPL
#ifndef DAT_DB_IMPL_DONE
#define DAT_DB_IMPL_DONE

void dat_conn_title(const dat_conninfo* ci, char* out, int n) {
    if (ci->kind == DB_NONE) { snprintf(out, n, "Not connected"); return; }
    char base[NG_NAME_MAX];
    /* The server's address alone (host or host\instance): the database the
       connection opened in is the toolbar combobox's business now,
       not the connection's name - the explorer node and the toolbar both say
       which server, and the combobox beside them says which database. */
    if (ci->kind == DB_TSQL) {
        snprintf(base, sizeof base, "%s", ci->server);
    } else {
        ng_path_base(ci->file, base, (int)sizeof base);
    }
    const char* what = ci->kind == DB_TSQL ? "SQL Server" : "SQLite";
    /* The name is what gets shortened, never the brackets. A label cut by
       snprintf ends "SQLite (orders.sq" - a name and a bracket that the tree then
       has to truncate again, and the reader cannot tell a clipped name from a
       database whose name really does end there. */
    int room = n - (int)strlen(what) - 4;   /* " (" + ")" + NUL around the name */
    if (room < 1) room = 1;
    snprintf(out, n, "%s (%.*s)", what, room, base);
}


int dat_conn_is_file(const char* name) {
    if (!name || !name[0]) return 0;
    if (name[0] == ':') return 0;                                  /* a colon name is not a path */
    if (!strncmp(name, "file:", 5) || !strncmp(name, "FILE:", 5)) return 0;
    if (strchr(name, '?') || strchr(name, '*') || strchr(name, '"')) return 0;
    return 1;
}


int dat_conn_seed(const char* name, char* out, int n) {
    if (out && n > 0) out[0] = 0;
    if (!dat_conn_is_file(name)) return 0;
    if (!out || n <= 0 || (int)strlen(name) >= n) return 0;   /* half a seed is worse than none */
    snprintf(out, (size_t)n, "%s", name);
    return 1;
}


void dat_conninfo_default(dat_conninfo* ci) {
    memset(ci, 0, sizeof(*ci));
    ci->kind = DB_SQLITE;
    /* No file: a SQLite connection writes to the file the Connect form names.
       There is no database the program opens by itself any more. */
    /* SQL Server authentication is the default half of the form: it is the mode
       that can be described by the fields a record holds, and the one that works
       against a server with no domain in sight. A Windows-auth connection says
       so by setting auth itself. */
    ci->auth = DAT_CONNA_SQL;
    ci->rowsLimit = NG_MAX_RESULT_ROWS;
    ci->encrypt = NG_ENC_REQUEST;   /* what the library does when not told, and the
                                         level that means "encrypt if the server can" */
    dat_conn_title(ci, ci->title, (int)sizeof ci->title);
}


void dat_enc_sentence(int asked, int negotiated, char* out, int n) {
    if (negotiated == 1)
        snprintf(out, (size_t)n, "the connection is encrypted");
    else if (negotiated < 0)
        snprintf(out, (size_t)n, "this server does not report whether the connection is encrypted");
    else if (asked == NG_ENC_REQUIRE)
        /* Encryption was insisted on and the server says the session is not encrypted:
           that is not a state to report neutrally. */
        snprintf(out, (size_t)n, "encryption was required and this server says the connection is NOT encrypted");
    else if (asked == NG_ENC_REQUEST)
        snprintf(out, (size_t)n, "the login was encrypted; the queries themselves are not");
    else
        snprintf(out, (size_t)n, "the connection is not encrypted, as asked");
}


int dat_db_dialect(const dat_db* db) {
    return db->kind == DB_TSQL ? NG_DIALECT_TSQL : NG_DIALECT_SQLITE;
}


void dat_results_init(dat_result* r, int n) { memset(r, 0, sizeof(dat_result) * (size_t)n); }


void dat_result_reset(dat_result* r) {
    free(r->stmt); r->stmt = NULL;
    if (r->cell) {
        for (int i = 0; i < r->nrows * ng_max(r->ncols, 1); i++) free(r->cell[i]);
        free(r->cell);
    }
    memset(r, 0, sizeof(*r));
}


void dat_result_free(dat_result* r) { dat_result_reset(r); }


void dat_result_rows_reset(dat_result* r) {
    if (r->cell) {
        for (int i = 0; i < r->nrows * ng_max(r->ncols, 1); i++) free(r->cell[i]);
        free(r->cell);
    }
    r->cell = NULL; r->nrows = 0; r->capacity = 0; r->truncated = 0;
}


void dat_results_free(dat_result* r, int n) {
    for (int i = 0; i < n; i++) dat_result_reset(&r[i]);
}


const char* dat_result_cell(const dat_result* r, int row, int col) {
    if (row < 0 || row >= r->nrows || col < 0 || col >= r->ncols) return "";
    const char* c = r->cell[(size_t)row * (size_t)r->ncols + (size_t)col];
    return c ? c : "";
}


void dat_sets_init(dat_setlist* s) { memset(s, 0, sizeof *s); }


void dat_sets_one(dat_setlist* s, dat_result* one) {
    memset(s, 0, sizeof *s); s->r = one; s->cap = 1; s->fixed = 1;
}


int dat_sets_room(dat_setlist* s) {
    if (s->n < s->cap) return 1;
    if (s->fixed) return 0;
    int cap = s->cap ? s->cap * 2 : NG_SETS_FIRST;
    dat_result* r = (dat_result*)realloc(s->r, sizeof(dat_result) * (size_t)cap);
    if (!r) return 0;
    memset(r + s->cap, 0, sizeof(dat_result) * (size_t)(cap - s->cap));
    s->r = r; s->cap = cap;
    return 1;
}


dat_result* dat_sets_next(dat_setlist* s) {
    if (!dat_sets_room(s)) { s->stopped = 1; return NULL; }
    dat_result* r = &s->r[s->n++];
    dat_result_reset(r);
    return r;
}


dat_result* dat_sets_answer(dat_setlist* s) {
    for (int i = 0; i < s->n; i++) if (s->r[i].isResult && !s->r[i].isError) return &s->r[i];
    return NULL;
}


void dat_sets_clear(dat_setlist* s) {
    for (int i = 0; i < s->n; i++) dat_result_reset(&s->r[i]);
    s->n = 0; s->stopped = 0;
}


void dat_sets_free(dat_setlist* s) {
    dat_sets_clear(s);
    if (!s->fixed) free(s->r);
    s->r = NULL; s->cap = 0;
}


int dat_db_msg_line(const char* msg, int baseLine) {
    const char* p = msg ? strstr(msg, "Line ") : 0;
    if (!p) return -1;
    int n = 0;
    if (sscanf(p + 5, "%d", &n) != 1 || n <= 0) return -1;
    return baseLine + n - 1;
}


int sql_newlines(const char* s, size_t from, size_t to) {
    int n = 0;
    for (size_t i = from; i < to; i++) if (s[i] == '\n') n++;
    return n;
}


void sql_batch_lines(dat_setlist* s, int first, int lineBase) {
    for (int i = first; i < s->n; i++) {
        if (!s->r[i].isError) continue;
        if (s->r[i].errLine > 0) { s->r[i].errLine += lineBase; continue; }
        int rel = dat_db_msg_line(s->r[i].msg, 1);      /* the line named in the text, or 0 */
        if (rel > 0) s->r[i].errLine = lineBase + rel;
    }
}


int dat_result_is_null(const dat_result* r, int row, int col) {
    if (row < 0 || row >= r->nrows || col < 0 || col >= r->ncols) return 1;
    return r->cell[(size_t)row * (size_t)r->ncols + (size_t)col] == NULL;
}


void dat_vals_free(char** vals, int n) {
    for (int c = 0; c < n; c++) { free(vals[c]); vals[c] = NULL; }
}


int dat_result_add_row(dat_result* r, char** values, int n) {
    if (r->nrows >= r->capacity) {
        int ncols = ng_max(r->ncols, 1);
        int cap = NG_MAX_RESULT_ROWS;
        int newCap = r->capacity ? r->capacity * 2 : 64;
        if (newCap > cap) newCap = cap;
        if (newCap <= r->capacity) return 0;                 /* full, and not going to grow */
        size_t old = sizeof(char*) * (size_t)r->capacity * (size_t)ncols;
        size_t total = sizeof(char*) * (size_t)newCap * (size_t)ncols;
        char** grown = (char**)realloc(r->cell, total);
        if (!grown) return 0;                          /* out of memory: the table stays as it was */
        r->cell = grown;
        memset((char*)r->cell + old, 0, total - old);      /* the spare rows are NULL */
        r->capacity = newCap;
    }
    char** dst = r->cell + (size_t)r->nrows * (size_t)r->ncols;
    for (int i = 0; i < r->ncols; i++) {
        const char* v = (i < n) ? values[i] : NULL;
        dst[i] = v ? ng_strdup(v) : NULL;
    }
    r->nrows++;
    return 1;
}


void dat_quote_ident(ng_str* out, const char* name, int dialect) {
    if (dialect == NG_DIALECT_TSQL) {
        ng_str_putc(out, '[');
        for (const char* p = name; *p; p++) { if (*p == ']') ng_str_putc(out, ']'); ng_str_putc(out, *p); }
        ng_str_putc(out, ']');
    } else {
        ng_str_putc(out, '"');
        for (const char* p = name; *p; p++) { if (*p == '"') ng_str_putc(out, '"'); ng_str_putc(out, *p); }
        ng_str_putc(out, '"');
    }
}


/* One word's forms. `ident` says the word is an identifier rather than a keyword;
   of an identifier the two cased forms touch only segment starts - Pascal's first
   letter, camel's first letter and each later segment's - and leave every other
   letter as written. */
static void sql_case_word(char* s, int len, int scase, int ident)
{
    int first = 1, seg = 0;
    for (int i = 0; i < len; i++) {
        char c = s[i];
        if (c == '_') { first = 1; seg++; continue; }
        int lower = (c >= 'a' && c <= 'z');
        if (!lower && !(c >= 'A' && c <= 'Z')) continue;   /* digits ride along */
        if (ident) {
            if      (scase == SQL_CASE_LOWER)  s[i] = (char)(lower ? c : c + 32);
            else if (scase == SQL_CASE_UPPER)  s[i] = (char)(lower ? c - 32 : c);
            /* Pascal cased the first segment's first letter and left every later
               letter as written; camel lowercases the first segment's first letter
               and capitalises each later segment's first */
            else if (scase == SQL_CASE_PASCAL) s[i] = (seg == 0 && first)
                                                    ? (char)(lower ? c - 32 : c) : c;
            else if (seg == 0)                 s[i] = (first ? (char)(lower ? c : c + 32) : c);
            else                               s[i] = (first ? (char)(lower ? c - 32 : c) : c);
        } else {
            if      (scase == SQL_CASE_UPPER)  s[i] = (char)(lower ? c - 32 : c);
            else if (scase == SQL_CASE_PASCAL) s[i] = first ? (char)(lower ? c - 32 : c)
                                                             : (char)(lower ? c : c + 32);
            else                               s[i] = (char)(lower ? c : c + 32);  /* lower and camel */
        }
        first = 0;
    }
}

void dat_sql_case(ng_str* q, int scase, int dialect)
{
    char* s = q->s;
    size_t n = q->len, i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '\'') {                       /* string literal: verbatim */
            i++;
            while (i < n) {
                if (s[i] == '\'') { if (i + 1 < n && s[i+1] == '\'') { i += 2; continue; } i++; break; }
                i++;
            }
            continue;
        }
        if (c == '[' || c == '"') {           /* quoted identifier: the words inside
            take the same cased forms as any identifier - underscores preserved - while
            the delimiters and any doubled delimiter stay exactly where the generator
            put them, so a cased name is still the name the database knows. */
            char close = (c == '[') ? ']' : '"';
            i++;
            while (i < n) {
                if (s[i] == close) { if (i + 1 < n && s[i+1] == close) { i += 2; continue; } i++; break; }
                char d = s[i];
                if ((d >= 'A' && d <= 'Z') || (d >= 'a' && d <= 'z') || d == '_') {
                    size_t w = i;
                    while (w < n && ((s[w] >= 'A' && s[w] <= 'Z') || (s[w] >= 'a' && s[w] <= 'z')
                                  || (s[w] >= '0' && s[w] <= '9') || s[w] == '_')) w++;
                    sql_case_word(s + i, (int)(w - i), scase, 1);
                    i = w;
                    continue;
                }
                i++;
            }
            continue;
        }
        if (c == '-' && i + 1 < n && s[i+1] == '-') {   /* comment: verbatim to EOL */
            while (i < n && s[i] != '\n') i++;
            continue;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
            size_t w = i;
            while (w < n && ((s[w] >= 'A' && s[w] <= 'Z') || (s[w] >= 'a' && s[w] <= 'z')
                          || (s[w] >= '0' && s[w] <= '9') || s[w] == '_')) w++;
            int len = (int)(w - i);
            int ph = len > 2 && s[i] == '_' && s[w-1] == '_';
            if (ph) for (size_t k = i + 1; k + 1 < w; k++) {
                char d = s[k];
                if (!((d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z')
                  || (d >= '0' && d <= '9') || d == '_')) { ph = 0; break; }
            }
            if (!ph) {
                /* the whole word is a keyword or it is not: one test per word */
                int ident = dat_sql_is_kw(s + i, len, dialect) ? 0 : 1;
                sql_case_word(s + i, len, scase, ident);
            }
            i = w;
            continue;
        }
        i++;
    }
}

int dat_obj_cmp(const void* a, const void* b) {
    const dat_obj* x = *(dat_obj* const*)a, * y = *(dat_obj* const*)b;
    int i = 0;
    for (;;) {
        char ca = x->name[i], cb = y->name[i];
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return 0;
        i++;
    }
}


dat_obj* dat_obj_new(dat_objkind kind, const char* name, const char* schema) {
    dat_obj* o = (dat_obj*)calloc(1, sizeof(dat_obj));
    if (!o) return NULL;
    o->kind = kind;
    snprintf(o->name, sizeof(o->name), "%s", name ? name : "");
    snprintf(o->schema, sizeof(o->schema), "%s", schema ? schema : "");
    return o;
}


dat_obj* dat_obj_add(dat_obj* parent, dat_objkind kind,
                                                const char* name, const char* schema) {
    if (!parent) return NULL;
    if (parent->nchild >= NG_MAX_TREE) return NULL;
    dat_obj* o = dat_obj_new(kind, name, schema);
    if (!o) return NULL;
    if (parent->nchild >= parent->capChild) {
        int cap = parent->capChild ? parent->capChild * 2 : 8;
        dat_obj** grown = (dat_obj**)realloc(parent->child, sizeof(dat_obj*) * (size_t)cap);
        if (!grown) { dat_obj_free(o); return NULL; }   /* out of memory: the parent stays as it was */
        parent->child = grown;
        parent->capChild = cap;
    }
    o->depth = parent->depth + 1;
    o->owner = parent->owner;
    snprintf(o->fqn, sizeof(o->fqn), "%s", parent->fqn[0] ? parent->fqn : name);
    parent->child[parent->nchild++] = o;
    return o;
}


void dat_obj_free(dat_obj* o) {
    if (!o) return;
    for (int i = 0; i < o->nchild; i++) dat_obj_free(o->child[i]);
    free(o->child);
    free(o);
}


void dat_obj_sort_children(dat_obj* o) {
    if (!o || o->nchild < 2) return;
    qsort(o->child, (size_t)o->nchild, sizeof(dat_obj*), dat_obj_cmp);
}


void dat_obj_add_db_folders(dat_obj* dbNode) {
    dat_obj_add(dbNode, OK_TABLES,        "Tables",        NULL);
    dat_obj_add(dbNode, OK_VIEWS,         "Views",         NULL);
    dat_obj_add(dbNode, OK_PROGRAMMABILITY, "Programmability", NULL);
}


int dat_obj_find_folder(dat_obj* dbNode, dat_objkind kind) {
    for (int i = 0; i < dbNode->nchild; i++) if (dbNode->child[i]->kind == kind) return i;
    return -1;
}


#ifdef DAT_WITH_SQLITE
char* sql_stmt_text(const char* start, const char* end) {
    while (end > start && (end[-1] == ';' || ng_is_space(end[-1]) || end[-1] == '\n')) end--;
    while (start < end && (ng_is_space(*start) || *start == '\n')) start++;
    if (start >= end) return NULL;
    char* t = (char*)malloc((size_t)(end - start) + 1);
    if (!t) return NULL;
    memcpy(t, start, (size_t)(end - start));
    t[end - start] = 0;
    return t;
}

#endif

#ifdef DAT_WITH_SQLITE
char* sql_page_sql(const char* stmt, int first, int count, int sortCol, int desc) {
    if (!stmt || !stmt[0] || first < 0 || count < 1) return NULL;
    ng_str q; ng_str_init(&q);
    ng_str_printf(&q, "SELECT * FROM (%s)", stmt);
    if (sortCol >= 0) ng_str_printf(&q, " ORDER BY %d %s", sortCol + 1, desc ? "DESC" : "ASC");
    ng_str_printf(&q, " LIMIT %d OFFSET %d", count, first);
    char* out = ng_strdup(ng_str_c(&q));
    ng_str_free(&q);
    return out;
}

#endif

#ifdef DAT_WITH_SQLITE
int sql_sqlite_count(sqlite3* h, const char* stmt) {
    if (!h || !stmt || !stmt[0]) return -1;
    char* q = (char*)malloc(strlen(stmt) + 32);
    if (!q) return -1;
    sprintf(q, "SELECT COUNT(*) FROM (%s)", stmt);
    sqlite3_stmt* st = NULL;
    int total = -1;
    if (sqlite3_prepare_v2(h, q, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) total = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    free(q);
    return total;
}

#endif

#ifdef DAT_WITH_SQLITE
void sql_sqlite_read(sqlite3* h, sqlite3_stmt* st, dat_result* r, int limit) {
    (void)h;
    int nCol = ng_min(sqlite3_column_count(st), NG_MAX_COLS);
    r->ncols = nCol;
    for (int c = 0; c < r->ncols; c++) {
        const char* nm = sqlite3_column_name(st, c);
        snprintf(r->colName[c], sizeof(r->colName[c]), "%s", nm ? nm : "");
        const char* dt = sqlite3_column_decltype(st, c);
        snprintf(r->colType[c], sizeof(r->colType[c]), "%s", dt ? dt : "");
    }
    if (nCol <= 0) return;
    r->isResult = 1;
    char* vals[NG_MAX_COLS];
    while (sqlite3_step(st) == SQLITE_ROW) {
        for (int c = 0; c < nCol; c++) {   /* nCol is already clamped to NG_MAX_COLS */
            int ctype = sqlite3_column_type(st, c);
            if (ctype == SQLITE_NULL) vals[c] = NULL;
            else if (ctype == SQLITE_BLOB) {
                char hex[NG_CELL_MAX];
                const unsigned char* b = (const unsigned char*)sqlite3_column_blob(st, c);
                int nb = sqlite3_column_bytes(st, c), o2 = 0;
                hex[o2++] = '0'; hex[o2++] = 'x';
                for (int k = 0; k < nb && o2 < (int)sizeof(hex) - 3; k++)
                    o2 += snprintf(hex + o2, sizeof(hex) - (size_t)o2, "%02X", b[k]);
                hex[o2] = 0;
                vals[c] = ng_strdup(hex);
            } else {
                const unsigned char* txt = sqlite3_column_text(st, c);
                vals[c] = txt ? ng_strdup((const char*)txt) : NULL;
            }
        }
        /* add_row copies the text; until it does, these strings are ours,
           including the row we then refuse. */
        if (r->nrows >= limit) { dat_vals_free(vals, nCol); r->truncated = 1; break; }
        if (!dat_result_add_row(r, vals, nCol)) { dat_vals_free(vals, nCol); r->truncated = 1; break; }
        dat_vals_free(vals, nCol);
    }
}

#endif

#ifdef DAT_WITH_SQLITE
int sql_sqlite_exec(dat_db* db, const char* sql, dat_setlist* out) {
    sqlite3* h = (sqlite3*)db->impl;
    if (!h) return -1;
    const char* p = sql;
    db->lastErr[0] = 0;
    while (*p) {
        while (*p == ';' || ng_is_space(*p) || *p == '\n') p++;
        if (!*p) break;
        sqlite3_stmt* st = NULL;
        const char* tail = NULL;
        double t0 = ng_now_ms();
        int rc = sqlite3_prepare_v2(h, p, -1, &st, &tail);
        if (rc != SQLITE_OK) {
            dat_result* r = dat_sets_next(out);
            if (!r) break;
            r->isError = 1;
            r->errNumber = rc;
            /* A line, not a byte. SQLite's error
               offset points at the token it tripped on (a better mark than the
               statement's start), so that is counted in lines when there is one, and
               the statement's own line when the error is not a token's. */
            int at = (int)(p - sql);
            int eo = sqlite3_error_offset(h);
            if (eo >= 0) at += eo;
            if (at < 0) at = (int)(p - sql);
            r->errLine = 1 + sql_newlines(sql, 0, (size_t)at);
            snprintf(r->msg, sizeof(r->msg), "%s", sqlite3_errmsg(h));
            snprintf(db->lastErr, sizeof(db->lastErr), "%s", r->msg);
            break;
        }
        const char* stmtStart = p;
        p = tail;
        dat_result* r = dat_sets_next(out);
        if (!r) { sqlite3_finalize(st); break; }

        /* A row set is asked for one window at a time, unless the shape of it
           refuses to be wrapped - and the engine's refusal, not my guess, decides
           that. A statement that cannot be paged is fetched to the row limit and
           says so, exactly as it always did. */
        int paged = 0;
        if (sqlite3_column_count(st) > 0) {
            char* text = sql_stmt_text(stmtStart, tail);
            char* win = text ? sql_page_sql(text, 0, NG_RESULT_PAGE, -1, 0) : NULL;
            sqlite3_stmt* wst = NULL;
            if (win && sqlite3_prepare_v2(h, win, -1, &wst, NULL) == SQLITE_OK) {
                sqlite3_finalize(st);
                st = wst;
                r->stmt = text; text = NULL;
                r->pageFirst = 0;
                paged = 1;
            }
            free(win);
            free(text);
        }
        /* The window is what stops the read - unless the person's own row limit is
           smaller, in which case that limit is the reason and stays said. */
        int window = paged ? ng_min(NG_RESULT_PAGE, db->ci.rowsLimit) : db->ci.rowsLimit;
        sql_sqlite_read(h, st, r, window);
        if (paged) {
            if (window >= NG_RESULT_PAGE) {
                r->truncated = 0;      /* nothing was cut short; a window was asked for */
                r->pageTotal = r->nrows >= window ? sql_sqlite_count(h, r->stmt) : r->nrows;
            } else {
                r->pageTotal = r->truncated ? -1 : r->nrows;
            }
        }

        if (sqlite3_column_count(st) <= 0) {
            /* DDL / DML: the statement only takes effect when stepped */
            sqlite3_step(st);
        }
        r->elapsedMs = ng_now_ms() - t0;
        int changes = sqlite3_changes(h);
        if (!r->isResult) {
            r->affectedKnown = 1;
            r->rowsAffected = changes;
            snprintf(r->msg, sizeof(r->msg), "(%d row%s affected)", changes, changes == 1 ? "" : "s");
        }
        sqlite3_finalize(st);
        if (r->truncated) {
            snprintf(r->msg, sizeof(r->msg), "(%d rows returned - result truncated at the row limit)", r->nrows);
        }
    }
    return out->n;
}

#endif

#ifdef DAT_WITH_SQLITE
int sql_sqlite_catalog(dat_db* db, dat_obj* root) {
    /* databases attached to the connection (main, temp, ...) */
    dat_result res; memset(&res, 0, sizeof res);
    dat_setlist s; dat_sets_one(&s, &res);
    int n = sql_sqlite_exec(db, "PRAGMA database_list;", &s);
    if (n < 1) return 0;
    for (int r = 0; r < res.nrows; r++) {
        const char* name = dat_result_cell(&res, r, 1);
        const char* path = dat_result_cell(&res, r, 2);
        /* "main" gets no node of its own: a SQLite file IS the database, so a
           node repeating the file's name is a level that says nothing and the
           folders hang straight off the connection node instead. An attached
           database keeps its own level - folders with no named database above
           them would not know which one they belong to. The folders carry the
           database name in fqn either way, so opening one reads the right one. */
        if (!strcmp(name, "main")) {
            dat_obj_add_db_folders(root);
            for (int i = 0; i < root->nchild; i++)
                snprintf(root->child[i]->fqn, sizeof(root->child[i]->fqn), "main");
            continue;
        }
        char label[NG_NAME_MAX];
        snprintf(label, sizeof(label), "%s%s%s", name, path && path[0] ? " (" : "", (path && path[0]) ? path : "");
        if (!path || !path[0]) snprintf(label, sizeof(label), "%s [memory]", name);
        dat_obj* d = dat_obj_add(root, OK_DATABASE, label, NULL);
        if (d) {
            snprintf(d->name, sizeof(d->name), "%s", name);
            dat_obj_add_db_folders(d);
            for (int i = 0; i < d->nchild; i++)
                snprintf(d->child[i]->fqn, sizeof(d->child[i]->fqn), "%s", name);
        }
    }
    dat_result_reset(&res);
    return root->nchild;
}

#endif

#ifdef DAT_WITH_SQLITE
int sql_sqlite_expand(dat_db* db, dat_obj* node) {
    ng_str q; ng_str_init(&q);
    /* the database a node belongs to is carried in fqn */

    if (node->kind == OK_DATABASE) {
        /* the database name may carry a " (path)" suffix: use the raw name */
        const char* dbc = node->name;
        if (node->nchild == 0) dat_obj_add_db_folders(node);
        int ti = dat_obj_find_folder(node, OK_TABLES);
        int vi = dat_obj_find_folder(node, OK_VIEWS);
        int pi = dat_obj_find_folder(node, OK_PROGRAMMABILITY);
        /* One query answers tables and views; the engine-reported type decides which
           folder each goes into. */
        if (ti >= 0 || vi >= 0) {
            ng_str_clear(&q);
            ng_str_printf(&q, "SELECT name, type FROM \"%s\".sqlite_master "
                                "WHERE type IN ('table','view') AND name NOT LIKE 'sqlite_%%' ORDER BY name;", dbc);
            dat_result res; memset(&res, 0, sizeof res);
            dat_setlist s; dat_sets_one(&s, &res);
            if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
                for (int r = 0; r < res.nrows; r++) {
                    const char* nm = dat_result_cell(&res, r, 0);
                    const char* ty = dat_result_cell(&res, r, 1);
                    int view = !strcmp(ty, "view");
                    int at = view ? vi : ti;
                    if (at < 0) continue;
                    dat_obj* t = dat_obj_add(node->child[at], view ? OK_VIEW : OK_TABLE, nm, NULL);
                    /* No "table"/"view" beside the name: the folder it stands in already
                       says which it is, and the row cannot be both. */
                    if (t) snprintf(t->fqn, sizeof(t->fqn), "%s", dbc);
                }
            }
            dat_result_reset(&res);
        }
        if (ti >= 0) node->child[ti]->loaded = 1;
        if (vi >= 0) node->child[vi]->loaded = 1;
        /* A SQLite database holds triggers and nothing else programmable: procs and
           functions only exist in a client that registers one (SQL Server stores them
           in the database), so folders for them could never hold a thing. Triggers is
           the one programmable object SQLite really keeps. */
        if (pi >= 0) {
            int tri = dat_obj_find_folder(node->child[pi], OK_TRIGGERS);
            if (tri < 0) {
                dat_obj_add(node->child[pi], OK_TRIGGERS, "Triggers", NULL);
                tri = dat_obj_find_folder(node->child[pi], OK_TRIGGERS);
            }
            if (tri < 0) { ng_str_free(&q); return 0; }   /* out of memory */
            ng_str_clear(&q);
            ng_str_printf(&q, "SELECT name, tbl_name FROM \"%s\".sqlite_master "
                                "WHERE type = 'trigger' AND name NOT LIKE 'sqlite_%%' ORDER BY name;", dbc);
            dat_result res; memset(&res, 0, sizeof res);
            dat_setlist s; dat_sets_one(&s, &res);
            if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
                for (int r = 0; r < res.nrows; r++) {
                    const char* nm = dat_result_cell(&res, r, 0);
                    const char* tbl = dat_result_cell(&res, r, 1);
                    dat_obj* g = dat_obj_add(node->child[pi]->child[tri], OK_TRIGGER, nm, NULL);
                    if (g) {
                        snprintf(g->fqn, sizeof(g->fqn), "%s", dbc);
                        if (tbl[0]) snprintf(g->detail, sizeof(g->detail), "on %s", tbl);
                    }
                }
            }
            dat_result_reset(&res);
            node->child[pi]->child[tri]->loaded = 1;
            node->child[pi]->loaded = 1;
        }
        ng_str_free(&q);
        return 0;
    }

    /* The flattened file connection: its folders hang straight off the connection
       node, with no database level between, so opening a folder reads the
       database itself. The one it reads is the name the folder carries in fqn -
       "main" unless the catalog said otherwise - and the queries are the same
       ones the database level ran. */
    if (node->kind == OK_TABLES || node->kind == OK_VIEWS) {
        const char* dbc = node->fqn[0] ? node->fqn : "main";
        int view = node->kind == OK_VIEWS;
        ng_str_clear(&q);
        ng_str_printf(&q, "SELECT name FROM \"%s\".sqlite_master "
                            "WHERE type = '%s' AND name NOT LIKE 'sqlite_%%' ORDER BY name;",
                        dbc, view ? "view" : "table");
        dat_result res; memset(&res, 0, sizeof res);
        dat_setlist s; dat_sets_one(&s, &res);
        if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
            for (int r = 0; r < res.nrows; r++) {
                dat_obj* t = dat_obj_add(node, view ? OK_VIEW : OK_TABLE,
                                         dat_result_cell(&res, r, 0), NULL);
                /* the database this table belongs to, so a generated query knows
                   where it lives - the same carrier the database level used */
                if (t) snprintf(t->fqn, sizeof(t->fqn), "%s", dbc);
            }
        }
        dat_result_reset(&res);
        ng_str_free(&q);
        return 0;
    }

    if (node->kind == OK_PROGRAMMABILITY) {
        /* A SQLite database holds triggers and nothing else programmable: procs and
           functions only exist in a client that registers one (SQL Server stores them
           in the database), so folders for them could never hold a thing. Triggers is
           the one programmable object SQLite really keeps, and it arrives with the
           folder's first open - the same answer the database level gave. */
        const char* dbc = node->fqn[0] ? node->fqn : "main";
        int tri = dat_obj_find_folder(node, OK_TRIGGERS);
        if (tri < 0) {
            dat_obj_add(node, OK_TRIGGERS, "Triggers", NULL);
            tri = dat_obj_find_folder(node, OK_TRIGGERS);
        }
        if (tri < 0) { ng_str_free(&q); return 0; }   /* out of memory */
        ng_str_clear(&q);
        ng_str_printf(&q, "SELECT name, tbl_name FROM \"%s\".sqlite_master "
                            "WHERE type = 'trigger' AND name NOT LIKE 'sqlite_%%' ORDER BY name;", dbc);
        dat_result res; memset(&res, 0, sizeof res);
        dat_setlist s; dat_sets_one(&s, &res);
        if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
            for (int r = 0; r < res.nrows; r++) {
                const char* nm = dat_result_cell(&res, r, 0);
                const char* tbl = dat_result_cell(&res, r, 1);
                dat_obj* g = dat_obj_add(node->child[tri], OK_TRIGGER, nm, NULL);
                if (g) {
                    snprintf(g->fqn, sizeof(g->fqn), "%s", dbc);
                    if (tbl[0]) snprintf(g->detail, sizeof(g->detail), "on %s", tbl);
                }
            }
        }
        dat_result_reset(&res);
        node->child[tri]->loaded = 1;
        ng_str_free(&q);
        return 0;
    }

    if (node->kind == OK_TABLE || node->kind == OK_VIEW) {
        const char* dbc = node->fqn[0] ? node->fqn : "main";
        ng_str_clear(&q);
        ng_str_printf(&q, "SELECT name, type, \"notnull\", pk FROM \"%s\".pragma_table_info('%s') ORDER BY cid;",
                        dbc, node->name);
        dat_obj* cols = dat_obj_add(node, OK_COLUMNS, "Columns", NULL);
        /* A view has no keys and no indexes of its own, so it gets no folders for
           them (the pragma queries would answer empty, and an empty folder that can
           never fill is what is being avoided here). */
        if (node->kind == OK_TABLE) {
            dat_obj_add(node, OK_INDEXES, "Indexes", NULL);
            dat_obj_add(node, OK_KEYS, "Keys", NULL);
        }
        (void)cols;
        dat_result res; memset(&res, 0, sizeof res);
        dat_setlist s; dat_sets_one(&s, &res);
        if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
            for (int r = 0; r < res.nrows; r++) {
                const char* nm = dat_result_cell(&res, r, 0);
                const char* ty = dat_result_cell(&res, r, 1);
                int notnull = atoi(dat_result_cell(&res, r, 2));
                int pk = atoi(dat_result_cell(&res, r, 3));
                dat_obj* c = dat_obj_add(node->child[dat_obj_find_folder(node, OK_COLUMNS)], OK_COLUMN, nm, NULL);
                if (c) {
                    snprintf(c->detail, sizeof(c->detail), "%s%s", ty[0] ? ty : "(no type)",
                             pk ? ", PK" : (notnull ? ", not null" : ", null"));
                    if (pk) c->flags |= OKF_PRIMARY;
                    if (!notnull && !pk) c->flags |= OKF_NULLABLE;
                }
            }
        }
        dat_result_reset(&res);
        /* Keys and indexes via pragma_index_list `origin`: `pk`/`u` (PRIMARY KEY /
           UNIQUE constraint) go under Keys, `c` (CREATE INDEX) under Indexes, and `a`
           (planner-built automatic index, discarded afterwards) is skipped - not part
           of the schema. Each node carries the columns it stands on in its detail -
           "PRIMARY KEY (a, b)" - read off the index itself with pragma_index_info: a
           pragma function cannot take a column of another table as its argument
           (measured: `pragma_index_info(il.name)` over a join of pragma_index_list
           answers "no such column"), so each index gets its own query. */
        ng_str_clear(&q);
        ng_str_printf(&q, "SELECT name, origin FROM \"%s\".pragma_index_list('%s') ORDER BY name;", dbc, node->name);
        /* The list is re-armed, not just the record: `dat_sets_one` is a fixed
           one-answer list, so after the first query the list is re-armed before the
           second runs, or the second answer's rows are dropped and read back empty. */
        dat_result_reset(&res);
        dat_sets_one(&s, &res);
        /* the inner queries carry a record and a list of their own: the outer
           answer is still being read while they run */
        dat_result ires; memset(&ires, 0, sizeof ires);
        dat_setlist is; dat_sets_one(&is, &ires);
        if (sql_sqlite_exec(db, ng_str_c(&q), &s) >= 1) {
            int ki = dat_obj_find_folder(node, OK_KEYS);
            int ii = dat_obj_find_folder(node, OK_INDEXES);
            for (int r = 0; r < res.nrows; r++) {
                const char* nm  = dat_result_cell(&res, r, 0);
                const char* org = dat_result_cell(&res, r, 1);
                if (!strcmp(org, "a")) continue;
                int isKey = !strcmp(org, "pk") || !strcmp(org, "u");
                int at = isKey ? ki : ii;
                if (at < 0) continue;
                char name[NG_NAME_MAX];
                snprintf(name, sizeof name, "%s", nm);
                dat_obj* k = dat_obj_add(node->child[at], isKey ? OK_KEY : OK_INDEX, name, NULL);
                if (!k) continue;
                /* the columns the key or index stands on, in the index's own
                   order; the name rides the literal's own quoting, every single
                   quote doubled */
                char icols[NG_NAME_MAX]; icols[0] = 0;
                ng_str lit; ng_str_init(&lit);
                for (const char* p = name; *p; p++) {
                    if (*p == '\'') ng_str_putc(&lit, '\'');
                    ng_str_putc(&lit, *p);
                }
                ng_str_clear(&q);
                ng_str_printf(&q, "SELECT name FROM \"%s\".pragma_index_info('%s');", dbc, ng_str_c(&lit));
                dat_result_reset(&ires);
                dat_sets_one(&is, &ires);
                if (sql_sqlite_exec(db, ng_str_c(&q), &is) >= 1) {
                    for (int rr = 0; rr < ires.nrows; rr++) {
                        const char* cn = dat_result_cell(&ires, rr, 0);
                        if (!cn || !cn[0]) continue;   /* an expression key names nothing */
                        size_t have = strlen(icols);
                        if (icols[0]) snprintf(icols + have, sizeof icols - have, ", %s", cn);
                        else snprintf(icols, sizeof icols, "%s", cn);
                    }
                }
                const char* base = !strcmp(org, "pk") ? "PRIMARY KEY" : (!strcmp(org, "u") ? "UNIQUE" : "INDEX");
                if (icols[0]) snprintf(k->detail, sizeof(k->detail), "%s (%s)", base, icols);
                else snprintf(k->detail, sizeof(k->detail), "%s", base);
                if (!strcmp(org, "pk")) k->flags |= OKF_PRIMARY;
                if (!strcmp(org, "u")) k->flags |= OKF_UNIQUE;
                ng_str_free(&lit);
            }
        }
        dat_result_reset(&res);
        /* Foreign keys: pragma_foreign_key_list answers one row per column pair -
           `id` numbers the constraint, `seq` orders its columns - so a node is
           built per id, its local and referenced columns joined in seq order.
           SQLite names no constraint of its own, so the node takes the name the
           tree shows: fk_<local column>_<referenced table>. The detail carries
           the whole shape - "FOREIGN KEY (cust) REFERENCES orders(id)" - the
           text the CREATE TABLE skeleton reads back. */
        int kfi = dat_obj_find_folder(node, OK_KEYS);
        if (kfi >= 0) {
            ng_str_clear(&q);
            ng_str_printf(&q, "SELECT id, \"table\", \"from\", \"to\" "
                                "FROM \"%s\".pragma_foreign_key_list('%s') ORDER BY id, seq;", dbc, node->name);
            dat_result_reset(&ires);
            dat_sets_one(&is, &ires);
            if (sql_sqlite_exec(db, ng_str_c(&q), &is) >= 1) {
                char lc[NG_NAME_MAX]; lc[0] = 0;
                char rc[NG_NAME_MAX]; rc[0] = 0;
                char rtab[NG_NAME_MAX]; rtab[0] = 0;
                dat_obj* kn = NULL;
                int lastId = -1;
                for (int r = 0; r < ires.nrows; r++) {
                    int id = atoi(dat_result_cell(&ires, r, 0));
                    const char* tb = dat_result_cell(&ires, r, 1);
                    const char* f  = dat_result_cell(&ires, r, 2);
                    const char* to = dat_result_cell(&ires, r, 3);
                    if (id != lastId) {
                        if (kn) snprintf(kn->detail, sizeof(kn->detail),
                                         "FOREIGN KEY (%s) REFERENCES %s(%s)", lc, rtab, rc);
                        lastId = id;
                        char fname[NG_NAME_MAX];
                        snprintf(fname, sizeof fname, "fk_%s_%s", f, tb);
                        kn = dat_obj_add(node->child[kfi], OK_KEY, fname, NULL);
                        if (kn) kn->flags |= OKF_FOREIGN;
                        lc[0] = 0; rc[0] = 0;
                        snprintf(rtab, sizeof rtab, "%s", tb);
                    }
                    if (!kn) continue;
                    size_t have = strlen(lc);
                    if (lc[0]) snprintf(lc + have, sizeof lc - have, ", %s", f);
                    else snprintf(lc, sizeof lc, "%s", f);
                    have = strlen(rc);
                    if (rc[0]) snprintf(rc + have, sizeof rc - have, ", %s", to);
                    else snprintf(rc, sizeof rc, "%s", to);
                }
                if (kn) snprintf(kn->detail, sizeof(kn->detail),
                                 "FOREIGN KEY (%s) REFERENCES %s(%s)", lc, rtab, rc);
            }
        }
        dat_result_reset(&ires);
        ng_str_free(&q);
        return 0;
    }

    if (node->kind == OK_COLUMNS) { /* re-read column list */
        dat_obj* fake = *node->child ? node->child[0] : NULL;
        (void)fake;
    }
    ng_str_free(&q);
    return 0;
}

#endif

#ifdef DAT_WITH_TDS
int tds_msghandler(DBPROCESS* hp, DBINT msgno, int msgstate, int severity,
                                            char* msgtext, char* srvname, char* proc, int line) {
    (void)proc;
    dat_db* db = (dat_db*)dbgetuserdata(hp);
    if (!db || !msgtext) return 1;
    if (severity > 10)
        snprintf(db->lastErr, sizeof(db->lastErr),
                 "Msg %d, Level %d, State %d, Server %s, Line %d\n%s",
                 (int)msgno, severity, msgstate, srvname ? srvname : "server", line, msgtext);
    else
        snprintf(db->lastInfo, sizeof(db->lastInfo), "%s", msgtext);
    return DAT_TDS_EX_TOSS;
}

#endif

#ifdef DAT_WITH_TDS
int tds_errhandler(DBPROCESS* hp, int severity, int dberr, int oserr,
                                            char* dberrstr, char* oserrstr) {
    (void)hp;
    char text[NG_MSG_MAX];
    snprintf(text, sizeof(text), "Client error %d (severity %d): %s%s%s",
             dberr, severity, dberrstr ? dberrstr : "(none)",
             oserrstr ? " - " : "", oserrstr ? oserrstr : "");
    dat_db* db = hp ? (dat_db*)dbgetuserdata(hp) : NULL;
    if (db && db->cliErrFn) db->cliErrFn(db->cliErrCtx, text);
    else fprintf(stderr, "SQLon: %s\n", text);
    return DAT_TDS_EX_TOSS;
}

#endif

#ifdef DAT_WITH_TDS
const char* tds_typename(int type) {
    switch (type) {
    case SYBINT1:      return "tinyint";
    case SYBINT2:      return "smallint";
    case SYBINT4:      return "int";
    case SYBINT8:      return "bigint";
    case SYBBIT:       return "bit";
    case SYBNUMERIC:   return "numeric";
    case SYBDECIMAL:   return "decimal";
    case SYBMONEY:     return "money";
    case SYBMONEY4:    return "smallmoney";
    case SYBFLT8:      return "float";
    case SYBREAL:      return "real";
    case SYBCHAR:      return "char";
    case SYBVARCHAR:   return "varchar";
    case SYBNVARCHAR:  return "nvarchar";
    case SYBTEXT:      return "text";
    case SYBDATETIME:  return "datetime";
    case SYBDATETIME4: return "smalldatetime";
    case SYBMSDATE:    return "date";
    case SYBMSDATETIME2: return "datetime2";
    case SYBMSDATETIMEOFFSET: return "datetimeoffset";
    case SYBBINARY:    return "binary";
    case SYBVARBINARY: return "varbinary";
    case SYBIMAGE:     return "image";
    case SYBMSTIME:    return "time";        /* 41: a whole column of blank cells without it */
    case 36:           return "uniqueidentifier";   /* no constant for this one in dblib */
    case 98:           return "sql_variant";        /* nor for this one */
    default:           return "";
    }
}

#endif

#ifdef DAT_WITH_TDS
int tds_cell_date(int type, DBPROCESS* hp, const void* src, char* out, int outSz) {
    DBDATEREC2 d;
    memset(&d, 0, sizeof d);
    if (outSz < 32 || dbanydatecrack(hp, &d, type, src) == FAIL) return 0;
    if (type == SYBMSTIME)                              /* a time has no day to name */
        snprintf(out, (size_t)outSz, "%02d:%02d:%02d", d.hour, d.minute, d.second);
    else if (type == SYBMSDATE)                         /* nor does a date have a time */
        snprintf(out, (size_t)outSz, "%04d-%02d-%02d", d.year, d.month, d.day);
    else
        snprintf(out, (size_t)outSz, "%04d-%02d-%02d %02d:%02d:%02d",
                 d.year, d.month, d.day, d.hour, d.minute, d.second);
    int o = (int)strlen(out);                           /* what is actually in the buffer,
                        not what snprintf would have written had there been room */
    if (o < 0 || o >= outSz - 9) return o;
    if (type == SYBDATETIME)                            /* 3.33 ms: three digits is honest */
        snprintf(out + o, (size_t)(outSz - o), ".%03d", d.nanosecond / 1000000);
    else if (type == SYBMSDATETIME2 || type == SYBMSDATETIMEOFFSET || type == SYBMSTIME)
        snprintf(out + o, (size_t)(outSz - o), ".%07d", d.nanosecond / 100);
    return (int)strlen(out);
}

#endif

#ifdef DAT_WITH_TDS
int sql_tds_exec(dat_db* db, const char* sql, dat_setlist* out) {
    DBPROCESS* hp = (DBPROCESS*)db->impl;
    if (!hp) return -1;
    db->lastErr[0] = 0;
    db->lastInfo[0] = 0;
    dbcmd(hp, sql);                        /* FreeTDS' dbcmd is not printf-like */
    double t0 = ng_now_ms();
    if (dbsqlexec(hp) == FAIL) {
        dat_result* r = dat_sets_next(out);
        if (r) {
            r->isError = 1;
            snprintf(r->msg, sizeof(r->msg), "%s",
                     db->lastErr[0] ? db->lastErr : "The query could not be executed.");
        }
        dbfreebuf(hp);
        return out->n;
    }
    /* one row of text values per pass; 64 x 512 is far too much for a stack
       array in a nested loop, so it lives in one place for the whole call */
    char (*buf)[NG_CELL_MAX] = (char(*)[NG_CELL_MAX])malloc(sizeof(char) * (size_t)NG_MAX_COLS * NG_CELL_MAX);
    char* vals[NG_MAX_COLS];
    if (!buf) return -1;

    for (;;) {
        int rc = dbresults(hp);
        if (rc == FAIL) {
            /* A statement that fails mid-batch arrives here, not as a pass of the
               loop below: FreeTDS answers dbresults() with FAIL when the statement's
               DONE token carries TDS_DONE_ERROR, and the ERROR token has already
               reached tds_msghandler on the way. Attach what arrived, then stop. */
            if (db->lastInfo[0] || db->lastErr[0]) {
                dat_result* r = dat_sets_next(out);
                if (r) {
                    if (db->lastInfo[0] && !r->msg[0])
                        snprintf(r->msg, sizeof(r->msg), "%s", db->lastInfo);
                    r->isError = 1;
                    if (db->lastErr[0])
                        snprintf(r->msg, sizeof(r->msg), "%s", db->lastErr);
                    db->lastInfo[0] = 0;
                    db->lastErr[0] = 0;
                }
            }
            break;
        }
        if (rc != SUCCEED) break;
        dat_result* r = dat_sets_next(out);
        if (!r) break;
        int nCol = dbnumcols(hp);
        if (nCol > 0) {
            r->isResult = 1;
            r->ncols = ng_min(nCol, NG_MAX_COLS);
            for (int c = 0; c < r->ncols; c++) {
                char* nm = dbcolname(hp, c + 1);
                snprintf(r->colName[c], sizeof(r->colName[c]), "%s", nm ? nm : "");
                snprintf(r->colType[c], sizeof(r->colType[c]), "%s", tds_typename(dbcoltype(hp, c + 1)));
            }
            while (dbnextrow(hp) != NO_MORE_ROWS) {
                if (r->nrows >= db->ci.rowsLimit) { r->truncated = 1; break; }
                for (int c = 0; c < r->ncols; c++) {
                    int len = dbdatlen(hp, c + 1);
                    int type = dbcoltype(hp, c + 1);
                    unsigned char* src = (unsigned char*)dbdata(hp, c + 1);
                    vals[c] = NULL;
                    /* NULL and "" both report dbdatlen() 0. A live server distinguishes
                       them: the NULL gives dbdata() NULL, the empty string a pointer.
                       Kept apart - the grid has no right to draw them the same. */
                    if (!src) continue;
                    if (len <= 0) { buf[c][0] = 0; vals[c] = buf[c]; continue; }
                    if (type == SYBIMAGE || type == SYBBINARY || type == SYBVARBINARY) {
                        int o = 0;
                        buf[c][o++] = '0'; buf[c][o++] = 'x';
                        for (int k = 0; k < len && o < NG_CELL_MAX - 3; k++)
                            o += snprintf(buf[c] + o, sizeof(buf[c]) - (size_t)o, "%02X", src[k]);
                        buf[c][o] = 0;
                    } else if (type == SYBDATETIME || type == SYBDATETIME4 ||
                               type == SYBMSDATE || type == SYBMSTIME ||
                               type == SYBMSDATETIME2 || type == SYBMSDATETIMEOFFSET) {
                        if (!tds_cell_date(type, hp, src, buf[c], NG_CELL_MAX)) continue;
                    } else {
                        /* Anything not already text (integers, money, bit,
                           uniqueidentifier) travels as bytes; copying them into a cell
                           copies control characters. dbconvert(SYBCHAR) asks the library
                           for the number or guid form. */
                        DBINT n = dbconvert(hp, type, src, (DBINT)len, SYBCHAR,
                                            (unsigned char*)buf[c], (DBINT)NG_CELL_MAX - 1);
                        if (n > 0) {
                            buf[c][ng_min((int)n, NG_CELL_MAX - 1)] = 0;
                        } else {
                            int k = ng_min(len, NG_CELL_MAX - 1);
                            memcpy(buf[c], src, (size_t)k);
                            buf[c][k] = 0;
                        }
                    }
                    vals[c] = buf[c];
                }
                if (!dat_result_add_row(r, vals, r->ncols)) { r->truncated = 1; break; }
            }
        } else {
            DBINT cnt = dbcount(hp);
            if (cnt >= 0) { r->affectedKnown = 1; r->rowsAffected = (int)cnt; }
        }
        r->elapsedMs = ng_now_ms() - t0;
        /* A notice is attached to the answer of the pass being read when it arrived -
           including a pass that was itself an answer: a RAISERROR ... WITH NOWAIT at
           the end of a procedure arrives while an answer is open, and that answer
           carries it. */
        if (db->lastInfo[0]) {
            if (!r->msg[0]) {
                snprintf(r->msg, sizeof(r->msg), "%s", db->lastInfo);
                db->lastInfo[0] = 0;         /* kept here now, and only cleared when kept */
            }
        }
        if (db->lastErr[0]) {                /* a real error belongs to this batch */
            r->isError = 1;
            snprintf(r->msg, sizeof(r->msg), "%s", db->lastErr);
            db->lastErr[0] = 0;
        }
    }
    free(buf);
    if (out->n == 0 && db->lastErr[0]) {
        dat_result* r = dat_sets_next(out);
        if (r) {
            r->isError = 1;
            snprintf(r->msg, sizeof(r->msg), "%s", db->lastErr);
        }
    }
    dbcancel(hp);
    return out->n;
}

#endif

int dat_db_row_is_system(const char* sysFlag) {
    return sysFlag && sysFlag[0] == '1';
}

#ifdef DAT_WITH_TDS
int sql_tds_catalog(dat_db* db, dat_obj* root) {
    dat_result res; memset(&res, 0, sizeof res);
    dat_setlist s; dat_sets_one(&s, &res);
    /* The system flag rides along with the name, and the server assigns it: the
       system databases are the ones the server numbered 1..4, whether the
       catalogue calls the column dbid (2000's sysdatabases) or database_id
       (sys.databases, which carries no is_system_db column of its own - asked
       of a live 2012 and 2025, and refused). The server decides what is a
       system database; a name list here would be a guess about servers this
       program has never seen. */
    int old = db->majorVersion && db->majorVersion < 9;
    const char* dbs = old
                    ? "SELECT name, CASE WHEN dbid BETWEEN 1 AND 4 THEN 1 ELSE 0 END FROM master..sysdatabases ORDER BY name;"
                    : "SELECT name, CASE WHEN database_id BETWEEN 1 AND 4 THEN 1 ELSE 0 END FROM sys.databases ORDER BY name;";
    int got = sql_tds_exec(db, dbs, &s);
    if (got < 1) {
        /* The version the connect recorded decides which catalogue to ask, and a
           connect whose version query failed leaves that number unknown - the
           query above then asks a 2000 server for a view it does not have. The
           other catalogue is asked once before giving up: the answer that comes
           back is the server's, whichever name it answered under, and a server
           that has neither catalogue was never going to list anything. */
        const char* alt = old
                    ? "SELECT name, CASE WHEN database_id BETWEEN 1 AND 4 THEN 1 ELSE 0 END FROM sys.databases ORDER BY name;"
                    : "SELECT name, CASE WHEN dbid BETWEEN 1 AND 4 THEN 1 ELSE 0 END FROM master..sysdatabases ORDER BY name;";
        dat_result_reset(&res);
        dat_sets_init(&s);
        dat_sets_one(&s, &res);
        got = sql_tds_exec(db, alt, &s);
        /* A first refusal answered by a second listing is not a fault worth the
           Messages pane - the same reading the encryption question takes. */
        if (got >= 1) db->lastErr[0] = 0;
    }
    if (got >= 1) {
        for (int r = 0; r < res.nrows; r++) {
            const char* nm = dat_result_cell(&res, r, 0);
            if (!nm[0]) continue;
            /* Hidden until the server node's context menu asks for them: master,
               model, msdb and tempdb crowd out the databases a person came to
               see, and the toggle on the server root is what lets them in. */
            if (!db->showSysDbs && dat_db_row_is_system(dat_result_cell(&res, r, 1))) continue;
            dat_obj* d = dat_obj_add(root, OK_DATABASE, nm, NULL);
            if (d) dat_obj_add_db_folders(d);
        }
    }
    dat_result_reset(&res);
    return root->nchild;
}

#endif

#ifdef DAT_WITH_TDS
int tds_folder(dat_obj* node, dat_objkind kind, const char* name) {
    int i = dat_obj_find_folder(node, kind);
    if (i >= 0) return i;
    dat_obj_add(node, kind, name, NULL);
    return dat_obj_find_folder(node, kind);
}

#endif

#ifdef DAT_WITH_TDS
/* One identifier as it must appear inside an OBJECT_ID('...') string literal:
   dat_quote_ident gives the brackets, and every single quote is doubled so a
   name containing one cannot end the literal early. */
static void tds_oid_ident(ng_str* out, const char* name) {
    ng_str b; ng_str_init(&b);
    dat_quote_ident(&b, name, NG_DIALECT_TSQL);
    for (const char* p = b.s ? b.s : name; *p; p++) {
        if (*p == '\'') ng_str_putc(out, '\'');
        ng_str_putc(out, *p);
    }
    ng_str_free(&b);
}

int sql_tds_expand(dat_db* db, dat_obj* node) {
    ng_str q; ng_str_init(&q);
    ng_str id; ng_str_init(&id);
    if (node->kind == OK_DATABASE) {
        if (node->nchild == 0) dat_obj_add_db_folders(node);
        int ti = dat_obj_find_folder(node, OK_TABLES);
        int vi = dat_obj_find_folder(node, OK_VIEWS);
        /* brackets so a database or schema name with a dot or a space in it
           still forms one identifier - built with dat_quote_ident, so a ']' inside
           the name cannot close the bracket early */
        dat_quote_ident(&id, node->name, NG_DIALECT_TSQL);
        /* Browsing must not move the session: every catalogue name below is
           qualified with the database, so no USE prefix - a USE would switch the
           SHARED connection's context to whichever database was browsed last, and
           the next query the person ran would land there.
           2000 has no schemas; the owner is the closest thing to one, and
           USER_NAME is how the old catalogue spells it */
        if (db->majorVersion && db->majorVersion < 9)
            ng_str_printf(&q, "SELECT USER_NAME(o.uid), o.name, "
                                "CASE WHEN o.xtype = 'V' THEN 1 ELSE 0 END "
                                "FROM %s..sysobjects o "
                                "WHERE o.xtype IN ('U','V') ORDER BY 1, 2;",
                            ng_str_c(&id));
        else
            ng_str_printf(&q, "SELECT s.name, o.name, "
                                "CASE WHEN o.type = 'V' THEN 1 ELSE 0 END FROM %s.sys.objects o "
                                "JOIN %s.sys.schemas s ON s.schema_id = o.schema_id "
                                "WHERE o.type IN ('U','V') ORDER BY s.name, o.name;",
                            ng_str_c(&id), ng_str_c(&id));
        /* Two records, whatever the batch puts in front of the answer. */
        dat_setlist s; dat_sets_init(&s);
        if (sql_tds_exec(db, ng_str_c(&q), &s) >= 1) {
            dat_result* res = dat_sets_answer(&s);
            if (res) {
                for (int r = 0; r < res->nrows; r++) {
                    const char* sch = dat_result_cell(res, r, 0);
                    const char* nm  = dat_result_cell(res, r, 1);
                    int isView = !strcmp(dat_result_cell(res, r, 2), "1");
                    if (!nm[0]) continue;
                    /* The type code decides the folder: the folder a row lands in
                       is asked per row. */
                    int at = isView ? vi : ti;
                    if (at < 0) continue;
                    dat_obj* t = dat_obj_add(node->child[at], isView ? OK_VIEW : OK_TABLE, nm, sch);
                    /* the database this table belongs to, so a generated query can
                       read [db].[schema].[table] instead of guessing it */
                    if (t) snprintf(t->database, sizeof(t->database), "%s", node->name);
                }
            }
        }
        dat_sets_free(&s);
        /* Both folders were read in the one answer above, whether or not the
           server had anything of each kind: a folder marked unread is an arrow
           over a list the tree already holds. */
        if (ti >= 0) node->child[ti]->loaded = 1;
        if (vi >= 0) node->child[vi]->loaded = 1;
        /* Programmability: this database's stored procedures and functions, one
           answer routed by the type code - 'P' is a procedure; 'FN', 'IF' and
           'TF' are the scalar, inline and table-valued functions. 2000 has no
           sys.objects and no sys.procedures, so each generation reads the type
           codes off its own catalogue. */
        int pi = dat_obj_find_folder(node, OK_PROGRAMMABILITY);
        if (pi >= 0) {
            int spi = tds_folder(node->child[pi], OK_PROCS, "Stored Procedures");
            int fni = tds_folder(node->child[pi], OK_FUNCS, "Functions");
            ng_str_clear(&q);
            if (db->majorVersion && db->majorVersion < 9)
                ng_str_printf(&q, "SELECT USER_NAME(o.uid), o.name, o.xtype "
                                    "FROM %s..sysobjects o "
                                    "WHERE o.xtype IN ('P','FN','IF','TF') ORDER BY 1, 2;",
                                ng_str_c(&id));
            else
                ng_str_printf(&q, "SELECT s.name, o.name, o.type FROM %s.sys.objects o "
                                    "JOIN %s.sys.schemas s ON s.schema_id = o.schema_id "
                                    "WHERE o.type IN ('P','FN','IF','TF') ORDER BY s.name, o.name;",
                                ng_str_c(&id), ng_str_c(&id));
            dat_setlist ps; dat_sets_init(&ps);
            if (sql_tds_exec(db, ng_str_c(&q), &ps) >= 1) {
                dat_result* res = dat_sets_answer(&ps);
                if (res) {
                    for (int r = 0; r < res->nrows; r++) {
                        const char* sch = dat_result_cell(res, r, 0);
                        const char* nm  = dat_result_cell(res, r, 1);
                        const char* ty  = dat_result_cell(res, r, 2);
                        if (!nm[0]) continue;
                        int isProc = ty[0] == 'P';
                        int at = isProc ? spi : fni;
                        if (at < 0) continue;
                        dat_obj* p = dat_obj_add(node->child[pi]->child[at],
                                                 isProc ? OK_PROC : OK_FUNC, nm, sch);
                        if (p) snprintf(p->detail, sizeof(p->detail), "%s",
                                        isProc ? "procedure" : "function");
                    }
                }
            }
            dat_sets_free(&ps);
            if (spi >= 0) node->child[pi]->child[spi]->loaded = 1;
            if (fni >= 0) node->child[pi]->child[fni]->loaded = 1;
            node->child[pi]->loaded = 1;
        }
        ng_str_free(&id);
        ng_str_free(&q);
        return 0;
    }
    if (node->kind == OK_TABLE || node->kind == OK_VIEW) {
        int ci = tds_folder(node, OK_COLUMNS, "Columns");
        /* A view has no keys and no indexes of its own: the Keys and Indexes
           folders hang off tables only - the same rule
           the SQLite expand kept. */
        int ki = node->kind == OK_TABLE ? tds_folder(node, OK_KEYS, "Keys") : -1;
        int ii = node->kind == OK_TABLE ? tds_folder(node, OK_INDEXES, "Indexes") : -1;
        /* The identifiers go through dat_quote_ident; the OBJECT_ID() pair rides
           along as one literal with single quotes doubled, so a schema or table
           name containing a quote or a bracket cannot break the statement.
           The literal carries the database the node belongs to - the part the
           node's fqn holds and the FROM clause is qualified with - FIRST, as a
           three-part name: OBJECT_ID given only schema.name resolves in the
           connection's default database, so browsing another database would
           answer NULL and the column list come back empty.
           The three parts resolve wherever the session sits, the default
           database included. The modern branch's
           FROM rides the same database: sys.columns is a per-database view,
           and an unqualified one reads the default database's - where the
           browsed table's object_id is not a row to match, three-part
           OBJECT_ID and all.
           The size rides on the catalogue's own columns: syscolumns'
           length/xprec/xscale on 2000, sys.columns' max_length/precision/scale
           on 2005 and after. COLUMNPROPERTY is not the size source: it is
           context-relative, and browsing never moves the shared session, so
           the function cannot answer for a tree that browses any database.
           The catalogue columns are deterministic and answer the same way on
           both generations: length/max_length count BYTES for the n* types -
           nchar(10) says 20, nvarchar(7) says 14 - so dat_col_size halves
           them for nchar/nvarchar; precision/scale carry the decimal pair
           exactly (decimal(10,2) says 10 and 2). The sizes render through
           dat_col_size. The identity flag rides COLUMNPROPERTY's
           'IsIdentity' and is context-relative like the rest of the function:
           it fires when the session sits in the object's database, and reads 0
           when it does not. */
        ng_str lit, fq; ng_str_init(&lit); ng_str_init(&fq);
        const char* dbc = node->fqn[0] ? node->fqn : "master";
        dat_quote_ident(&fq, dbc, NG_DIALECT_TSQL);
        tds_oid_ident(&lit, dbc);
        ng_str_putc(&lit, '.');
        tds_oid_ident(&lit, node->schema);
        ng_str_putc(&lit, '.');
        tds_oid_ident(&lit, node->name);
        /* The statement is built in pieces, each through its own ng_str_printf:
           the helper formats into a 512-byte stack buffer, and the whole
           statement - the three-part literal several times over - can run past
           that in one piece. The pieces keep the statement exactly as it
           was written, only never assembled past the buffer. */
        if (db->majorVersion && db->majorVersion < 9) {
            ng_str_printf(&q, "SELECT c.name, TYPE_NAME(c.xusertype), "
                                "CASE WHEN c.isnullable = 1 THEN 1 ELSE 0 END, ");
            ng_str_printf(&q, "CASE WHEN COLUMNPROPERTY(OBJECT_ID('%s'), c.name, 'IsIdentity') = 1 "
                                "THEN 1 ELSE 0 END, ", ng_str_c(&lit));
            ng_str_printf(&q, "c.length, c.xprec, c.xscale "
                                "FROM %s..syscolumns c ", ng_str_c(&fq));
            ng_str_printf(&q, "WHERE c.id = OBJECT_ID('%s') ORDER BY c.colid;", ng_str_c(&lit));
        } else {
            ng_str_printf(&q, "SELECT c.name, TYPE_NAME(c.user_type_id), "
                                "CASE WHEN c.is_nullable = 1 THEN 1 ELSE 0 END, ");
            ng_str_printf(&q, "CASE WHEN COLUMNPROPERTY(OBJECT_ID('%s'), c.name, 'IsIdentity') = 1 "
                                "THEN 1 ELSE 0 END, ", ng_str_c(&lit));
            ng_str_printf(&q, "c.max_length, c.precision, c.scale "
                                "FROM %s.sys.columns c ", ng_str_c(&fq));
            ng_str_printf(&q, "WHERE c.object_id = OBJECT_ID('%s') ORDER BY c.column_id;", ng_str_c(&lit));
        }
        dat_result res; memset(&res, 0, sizeof res);
        dat_setlist s; dat_sets_one(&s, &res);
        if (sql_tds_exec(db, ng_str_c(&q), &s) >= 1 && ci >= 0) {
            for (int r = 0; r < res.nrows; r++) {
                const char* nm  = dat_result_cell(&res, r, 0);
                const char* ty  = dat_result_cell(&res, r, 1);
                if (!nm[0]) continue;
                dat_obj* c = dat_obj_add(node->child[ci], OK_COLUMN, nm, node->schema);
                if (!c) continue;
                int nullable = !strcmp(dat_result_cell(&res, r, 2), "1");
                int identity = !strcmp(dat_result_cell(&res, r, 3), "1");
                /* The size in the type's own spelling: "varchar(50), not null",
                   "decimal(10,2), null" - a NULL cell reads as 0, and a type
                   with no size to say takes none (dat_col_size). */
                char size[40];
                dat_col_size(size, sizeof size, ty,
                             atol(dat_result_cell(&res, r, 4)),
                             atol(dat_result_cell(&res, r, 5)),
                             atol(dat_result_cell(&res, r, 6)));
                snprintf(c->detail, sizeof(c->detail), "%s%s, %s", ty[0] ? ty : "?", size,
                         nullable ? "null" : "not null");
                if (nullable) c->flags |= OKF_NULLABLE;
                if (identity) c->flags |= OKF_IDENTITY;
            }
        }
        /* Keys: the PRIMARY KEY and FOREIGN KEY constraints over the table, each
           with the columns it stands on - the two answers in one batch, record 0
           the PK rows (name, column), record 1 the FK rows (name, local column,
           referenced table, referenced column). 2000 has no constraint catalogue
           holding the columns in one place: a PK constraint's sysconstraints row
           carries colid 0 (measured), so the PK's columns ride the PK's own
           index - sysindexkeys over the index named after the constraint - and a
           foreign key's columns ride sysforeignkeys, whose fkeyid/rkeyid are the
           referencing/referenced table ids and fkey/rkey the column ids within
           each (measured). 2005 and after answer both off sys.key_constraints
           and sys.foreign_keys. Rows of one constraint arrive together, ordered,
           so the grouping below reads them as they come. */
        if (ki >= 0) {
            ng_str_clear(&q);
            if (db->majorVersion && db->majorVersion < 9) {
                ng_str_printf(&q, "SELECT o.name, c.name FROM %s..sysobjects o ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..sysindexes i ON i.id = o.parent_obj AND i.name = o.name ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..sysindexkeys k ON k.id = i.id AND k.indid = i.indid ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..syscolumns c ON c.id = i.id AND c.colid = k.colid ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE o.xtype = 'PK' AND o.parent_obj = OBJECT_ID('%s') ", ng_str_c(&lit));
                ng_str_printf(&q, "ORDER BY o.name, k.keyno; ");
                ng_str_printf(&q, "SELECT f.name, lc.name, rt.name, rc.name FROM %s..sysobjects f ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..sysforeignkeys sk ON sk.constid = f.id AND f.xtype = 'F' ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..syscolumns lc ON lc.id = sk.fkeyid AND lc.colid = sk.fkey ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..sysobjects rt ON rt.id = sk.rkeyid ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..syscolumns rc ON rc.id = sk.rkeyid AND rc.colid = sk.rkey ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE f.parent_obj = OBJECT_ID('%s') ORDER BY f.name, sk.keyno;", ng_str_c(&lit));
            } else {
                ng_str_printf(&q, "SELECT kc.name, c.name FROM %s.sys.key_constraints kc ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.index_columns ic ON ic.[object_id] = kc.parent_object_id ", ng_str_c(&fq));
                ng_str_printf(&q, "AND ic.index_id = kc.unique_index_id AND ic.is_included_column = 0 ");
                ng_str_printf(&q, "JOIN %s.sys.columns c ON c.[object_id] = kc.parent_object_id AND c.column_id = ic.column_id ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE kc.parent_object_id = OBJECT_ID('%s') AND kc.type = 'PK' ", ng_str_c(&lit));
                ng_str_printf(&q, "ORDER BY kc.name, ic.key_ordinal; ");
                ng_str_printf(&q, "SELECT fk.name, c.name, rt.name, rc.name FROM %s.sys.foreign_keys fk ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.foreign_key_columns fkc ON fkc.constraint_object_id = fk.object_id ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.columns c ON c.[object_id] = fk.parent_object_id AND c.column_id = fkc.parent_column_id ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.tables rt ON rt.[object_id] = fk.referenced_object_id ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.columns rc ON rc.[object_id] = fk.referenced_object_id AND rc.column_id = fkc.referenced_column_id ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE fk.parent_object_id = OBJECT_ID('%s') ORDER BY fk.name, fkc.constraint_column_id;", ng_str_c(&lit));
            }
            dat_setlist ks; dat_sets_init(&ks);
            if (sql_tds_exec(db, ng_str_c(&q), &ks) >= 1) {
                char cname[NG_NAME_MAX];
                char cols[NG_NAME_MAX];
                char lcols[NG_NAME_MAX];
                char rcols[NG_NAME_MAX];
                char rtab[NG_NAME_MAX];
                dat_obj* kn = NULL;
                int seen = 0;   /* 0 = the PK answer, 1 = the FK answer */
                for (int i = 0; i < ks.n; i++) {
                    dat_result* ksres = &ks.r[i];
                    if (ksres->isError || !ksres->isResult) continue;
                    seen++;
                    int isFk = seen == 2;
                    cname[0] = 0; cols[0] = 0; lcols[0] = 0; rcols[0] = 0; rtab[0] = 0;
                    kn = NULL;
                    for (int r = 0; r < ksres->nrows; r++) {
                        const char* nm = dat_result_cell(ksres, r, 0);
                        if (strcmp(nm, cname)) {
                            if (kn && !isFk) snprintf(kn->detail, sizeof(kn->detail), "PRIMARY KEY (%s)", cols);
                            if (kn && isFk) snprintf(kn->detail, sizeof(kn->detail),
                                                     "FOREIGN KEY (%s) REFERENCES %s(%s)", lcols, rtab, rcols);
                            snprintf(cname, sizeof cname, "%s", nm);
                            kn = dat_obj_add(node->child[ki], OK_KEY, cname, node->schema);
                            if (kn) kn->flags |= isFk ? OKF_FOREIGN : OKF_PRIMARY;
                            cols[0] = 0; lcols[0] = 0; rcols[0] = 0; rtab[0] = 0;
                        }
                        if (!kn) continue;
                        if (!isFk) {
                            size_t have = strlen(cols);
                            if (cols[0]) snprintf(cols + have, sizeof cols - have, ", %s", dat_result_cell(ksres, r, 1));
                            else snprintf(cols, sizeof cols, "%s", dat_result_cell(ksres, r, 1));
                        } else {
                            size_t have = strlen(lcols);
                            if (lcols[0]) snprintf(lcols + have, sizeof lcols - have, ", %s", dat_result_cell(ksres, r, 1));
                            else snprintf(lcols, sizeof lcols, "%s", dat_result_cell(ksres, r, 1));
                            if (!rtab[0]) snprintf(rtab, sizeof rtab, "%s", dat_result_cell(ksres, r, 2));
                            have = strlen(rcols);
                            if (rcols[0]) snprintf(rcols + have, sizeof rcols - have, ", %s", dat_result_cell(ksres, r, 3));
                            else snprintf(rcols, sizeof rcols, "%s", dat_result_cell(ksres, r, 3));
                        }
                    }
                    if (kn && !isFk) snprintf(kn->detail, sizeof(kn->detail), "PRIMARY KEY (%s)", cols);
                    if (kn && isFk) snprintf(kn->detail, sizeof(kn->detail),
                                             "FOREIGN KEY (%s) REFERENCES %s(%s)", lcols, rtab, rcols);
                }
            }
            dat_sets_free(&ks);
        }
        /* Indexes: the table's own indexes that are not the PK's - name, the
           unique marker and the key columns. 2000 reads INDEXPROPERTY's
           'IsUnique' (measured off a probe table: 1 for the PK and for a unique
           index, 0 for a plain one) and leaves the PK's index out by its
           sysobjects row; 2005 and after read sys.indexes.is_unique and leave
           the PK's index out by its key_constraints row. INCLUDEd columns are
           not key columns and stay out (is_included_column); a heap's nameless
           index_id 0 stays out with the name check. */
        if (ii >= 0) {
            ng_str_clear(&q);
            if (db->majorVersion && db->majorVersion < 9) {
                ng_str_printf(&q, "SELECT i.name, INDEXPROPERTY(i.id, i.name, 'IsUnique'), c.name ");
                ng_str_printf(&q, "FROM %s..sysindexes i ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..sysindexkeys k ON k.id = i.id AND k.indid = i.indid ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s..syscolumns c ON c.id = i.id AND c.colid = k.colid ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE i.id = OBJECT_ID('%s') AND i.name IS NOT NULL ", ng_str_c(&lit));
                ng_str_printf(&q, "AND NOT EXISTS (SELECT 1 FROM %s..sysobjects o2 ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE o2.parent_obj = i.id AND o2.name = i.name AND o2.xtype = 'PK') ");
                ng_str_printf(&q, "ORDER BY i.name, k.keyno;", ng_str_c(&lit));
            } else {
                ng_str_printf(&q, "SELECT i.name, i.is_unique, c.name ");
                ng_str_printf(&q, "FROM %s.sys.indexes i ", ng_str_c(&fq));
                ng_str_printf(&q, "JOIN %s.sys.index_columns ic ON ic.[object_id] = i.[object_id] ", ng_str_c(&fq));
                ng_str_printf(&q, "AND ic.index_id = i.index_id AND ic.is_included_column = 0 ");
                ng_str_printf(&q, "JOIN %s.sys.columns c ON c.[object_id] = i.[object_id] AND c.column_id = ic.column_id ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE i.[object_id] = OBJECT_ID('%s') AND i.name IS NOT NULL ", ng_str_c(&lit));
                ng_str_printf(&q, "AND NOT EXISTS (SELECT 1 FROM %s.sys.key_constraints kc ", ng_str_c(&fq));
                ng_str_printf(&q, "WHERE kc.unique_index_id = i.index_id AND kc.type = 'PK' ");
                ng_str_printf(&q, "AND kc.parent_object_id = i.[object_id]) ");
                ng_str_printf(&q, "ORDER BY i.name, ic.key_ordinal;", ng_str_c(&lit));
            }
            dat_result_reset(&res);
            dat_sets_one(&s, &res);
            if (sql_tds_exec(db, ng_str_c(&q), &s) >= 1) {
                char iname[NG_NAME_MAX];
                char cols[NG_NAME_MAX];
                dat_obj* ix = NULL;
                int uniq = 0;
                iname[0] = 0; cols[0] = 0;
                for (int r = 0; r < res.nrows; r++) {
                    const char* nm = dat_result_cell(&res, r, 0);
                    int u = !strcmp(dat_result_cell(&res, r, 1), "1");
                    if (strcmp(nm, iname) || u != uniq) {
                        if (ix) snprintf(ix->detail, sizeof(ix->detail), "%s (%s)",
                                         uniq ? "UNIQUE" : "INDEX", cols);
                        snprintf(iname, sizeof iname, "%s", nm);
                        uniq = u;
                        ix = dat_obj_add(node->child[ii], OK_INDEX, iname, node->schema);
                        if (ix && uniq) ix->flags |= OKF_UNIQUE;
                        cols[0] = 0;
                    }
                    if (!ix) continue;
                    size_t have = strlen(cols);
                    if (cols[0]) snprintf(cols + have, sizeof cols - have, ", %s", dat_result_cell(&res, r, 2));
                    else snprintf(cols, sizeof cols, "%s", dat_result_cell(&res, r, 2));
                }
                if (ix) snprintf(ix->detail, sizeof(ix->detail), "%s (%s)", uniq ? "UNIQUE" : "INDEX", cols);
            }
        }
        dat_result_reset(&res);
        ng_str_free(&lit);
        ng_str_free(&fq);
        ng_str_free(&q);
        ng_str_free(&id);
        return 0;
    }
    ng_str_free(&id);
    ng_str_free(&q);
    return 0;
}

#endif

void dat_db_own(dat_db* db) {
#ifdef DAT_WITH_TDS
    if (db->kind == DB_TSQL && db->impl) dbsetuserdata((DBPROCESS*)db->impl, (BYTE*)db);
#else
    (void)db;
#endif
}

int dat_db_page(dat_db* db, dat_result* r, int first, int count,
                                          int sortCol, int desc) {
    if (!db->connected || !r || !r->stmt || !r->stmt[0] || first < 0 || count < 1) return 0;
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE) {
        sqlite3* h = (sqlite3*)db->impl;
        char* win = sql_page_sql(r->stmt, first, count, sortCol, desc);
        if (!win) return 0;
        sqlite3_stmt* st = NULL;
        if (!h || sqlite3_prepare_v2(h, win, -1, &st, NULL) != SQLITE_OK) {
            sqlite3_finalize(st); free(win); return 0;
        }
        free(win);
        dat_result_rows_reset(r);
        r->isError = 0;
        sql_sqlite_read(h, st, r, count);
        sqlite3_finalize(st);
        r->pageFirst = first;
        if (r->pageTotal < 0) r->pageTotal = first + r->nrows;   /* the best we now know */
        return 1;
    }
#endif
    return 0;
}


int dat_db_more(dat_db* db, dat_result* r, int sortCol, int desc) {
    if (!db->connected || !r || !r->stmt || !r->stmt[0] || r->ncols <= 0) return 0;
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE) {
        sqlite3* h = (sqlite3*)db->impl;
        int first = r->pageFirst + r->nrows;
        char* win = sql_page_sql(r->stmt, first, NG_RESULT_PAGE, sortCol, desc);
        if (!win) return 0;
        sqlite3_stmt* st = NULL;
        if (!h || sqlite3_prepare_v2(h, win, -1, &st, NULL) != SQLITE_OK) {
            sqlite3_finalize(st); free(win); return 0;
        }
        free(win);
        int before = r->nrows;
        /* The record's own cap is the last word: past it, add_row refuses and the
           read marks the answer truncated, which is the sentence for "the rest is on
           the server and not in this process". */
        sql_sqlite_read(h, st, r, r->pageFirst + NG_MAX_RESULT_ROWS);
        sqlite3_finalize(st);
        return r->nrows > before;
    }
#endif
    return 0;
}



/* Wipe a secret out of memory. A plain memset on a buffer the compiler believes
   is dead is free to vanish, and a password that outlives its login is a
   password this program promises nowhere to keep (dat_conn.h refuses password=
   lines on the strength of that promise). The volatile walk is not free to
   vanish; spelled here for the same reason the app layer spells ui_bzero. */
static void dat_db_scrub(char* p, size_t n) {
    volatile unsigned char* v = (volatile unsigned char*)p;
    while (n--) *v++ = 0;
}

int dat_db_open(dat_db* db, const dat_conninfo* ci, char* err, int errSz) {
    memset(db, 0, sizeof(*db));
    db->ci = *ci;
    /* The login below is handed the caller's copy - dbsetlname copies the user
       and password out of `ci` into the login record - so the stored record
       never needs the secret. Zero it the moment it is copied, or a core dump
       or a memory scan of a long-lived session finds a password the program
       says it does not keep, and every failure path below is covered too. */
    dat_db_scrub(db->ci.password, sizeof db->ci.password);
    db->kind = ci->kind;
    db->lastErr[0] = 0;
    db->lastInfo[0] = 0;
    if (err && errSz) err[0] = 0;
    switch (ci->kind) {
#ifdef DAT_WITH_SQLITE
        case DB_SQLITE: {
            sqlite3* h = NULL;
            /* A SQLite connection is a file connection: there is no database to
               open without one, and the Connect form is where the name comes from. */
            if (!ci->file[0]) {
                if (err && errSz) snprintf(err, errSz, "no database file was named");
                return -1;
            }
            int rc = sqlite3_open_v2(ci->file, &h, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
            if (rc != SQLITE_OK) {
                if (err && errSz) snprintf(err, errSz, "%s", h ? sqlite3_errmsg(h) : "cannot open database");
                if (h) sqlite3_close(h);
                return -1;
            }
            sqlite3_extended_result_codes(h, 1);
            db->impl = h;
            break;
        }
#endif
#ifdef DAT_WITH_TDS
        case DB_TSQL: {
            /* dbinit / dberrhandle / dbmsghandle are process wide in FreeTDS, so
               they run once per process rather than once per connection - and
               exactly once: the database-list fetch runs dat_db_open on a worker
               thread (src/ui_conn.h) while a Connect press can arrive on the UI
               thread, so the guard is atomic. The first thread through
               initialises; the others wait for the flag to leave "in progress"
               instead of racing dbinit() and double-registering the handlers. */
            static _Atomic int tdsInit = 0;   /* 0 = not yet, 1 = in progress, 2 = done */
            for (;;) {
                int st = atomic_load_explicit(&tdsInit, memory_order_acquire);
                if (st == 2) break;
                int notYet = 0;
                if (st == 0 && atomic_compare_exchange_strong(&tdsInit, &notYet, 1)) {
                    /* No dbsetversion() here, deliberately: measured dead - FreeTDS 1.5.5
                       ignores dbsetversion()/dbsetlversion() while the config says "auto"
                       (every installation tried). Auto-negotiation is also right (2000
                       settles on 7.1, 2012/2025 on 7.4); the tier pins TDSVER and checks
                       the wire for the version actually used. */
                    if (dbinit() == FAIL) {
                        atomic_store_explicit(&tdsInit, 0, memory_order_release);
                        snprintf(err, errSz, "FreeTDS could not initialise (no libsybdb?)");
                        return -1;
                    }
                    dberrhandle(tds_errhandler);
                    dbmsghandle(tds_msghandler);
                    atomic_store_explicit(&tdsInit, 2, memory_order_release);
                    break;
                }
                /* st == 1, or the exchange lost to another thread: someone else
                   is (or has just been) initialising - loop and read the answer */
            }
            LOGINREC* lg = dblogin();
            if (!lg) { snprintf(err, errSz, "dblogin failed"); return -1; }
            DBSETLAPP(lg, NG_APP_NAME);
            /* The port is a field of its own, not a suffix on the address: `host,1433`
               is the Sybase/ODBC spelling and FreeTDS refuses it ("Server name not found
               in configuration files" - measured). DBSETLPORT is honoured: 1433 reaches a
               server, 1434 (nothing listening on the same host) fails. */
            if (ci->port > 0) DBSETLPORT(lg, (DBSMALLINT)ci->port);
            /* Encryption as asked in the dialog; what was negotiated is read back off
               the server below rather than assumed. */
            dbsetlname(lg, ng_encName[ci->encrypt >= 0 && ci->encrypt <= NG_ENC_REQUIRE
                                       ? ci->encrypt : NG_ENC_REQUEST], DBSETENCRYPTION);
            /* Two logins, and the difference is what is *not* sent. SQL Server
               authentication carries the account and its password. Windows
               (integrated) authentication carries neither: dblib is told the
               login is a network login - DBSETLNETWORKAUTH empties the user and
               password after freetds.conf has been read - so the login packet
               leaves the account name empty, which is the one thing FreeTDS
               reads as "ask the operating system" (src/tds/login.c,
               tds7_send_login: an empty user name routes to SSPI's Negotiate,
               Kerberos where a domain answers for the server's SPN, NTLM
               everywhere else). Going through the flag rather than riding on
               the user box happening to be empty also keeps a hand-edited
               connections file honest: `auth=windows` beside a `user=` line
               stays a Windows login instead of quietly becoming SQL Server
               authentication. */
            if (ci->auth == DAT_CONNA_WIN) {
#ifdef _WIN32
                DBSETLNETWORKAUTH(lg, 1);
#else
                /* Integrated authentication is the operating system's own logon,
                   and this build's FreeTDS has no security interface to ask
                   (SSPI is Windows-only in FreeTDS). Reached dblib anyway, the
                   attempt fails as a protocol error that reads like a server
                   fault - measured: the login packet is rejected after the GSS
                   handshake dies for want of an identity - and the person is
                   left checking the server name. Said here instead, as what it
                   is. The unit test for this refusal runs only where the TDS
                   backend is compiled in (SQLO_TDS=1). */
                snprintf(err, errSz,
                         "Windows authentication is the operating system's own logon, "
                         "which only the Windows build has. Use SQL Server authentication "
                         "on this build.");
                return -1;
#endif
            } else if (ci->user[0]) {
                DBSETLUSER(lg, ci->user);
                DBSETLPWD(lg, ci->password);
            }
            if (ci->database[0]) DBSETLDBNAME(lg, ci->database);
            DBPROCESS* hp = dbopen(lg, ci->server[0] ? ci->server : "localhost");
            dbloginfree(lg);
            if (hp == NULL) {
                snprintf(err, errSz,
                         "Cannot connect to %s.\nCheck the server name and port, and that FreeTDS "
                         "has an entry for it in freetds.conf.",
                         ci->server[0] ? ci->server : "localhost");
                return -1;
            }
            /* the login record may not be honoured by older servers */
            if (ci->database[0]) dbuse(hp, ci->database);
            db->impl = hp;
            dbsetuserdata(hp, (BYTE*)db);   /* the message handler finds the db here */
            /* Which catalogue to ask. The 2005 view names (sys.databases, sys.objects,
               sys.columns) do not exist on a 2000 server: they answer "Invalid object
               name" and the explorer renders a server with no databases. Asked of the
               server itself (one query at connect) rather than guessed from the
               protocol version - the negotiated protocol is not the server's release. */
            {
                dat_result vr; memset(&vr, 0, sizeof vr);
                dat_setlist vs; dat_sets_one(&vs, &vr);
                /* ProductVersion, converted at the server. dblib refuses to convert an
                   sql_variant client-side ("Requested data conversion does not exist"),
                   so it must arrive as text. Numeric properties are worse:
                   CAST(SERVERPROPERTY('MajorVersion') AS varchar(20)) answers twenty
                   spaces on both 2000 and 2025. The dotted string survives the trip on
                   every server tried. */
                if (sql_tds_exec(db, "SELECT CONVERT(varchar(20), SERVERPROPERTY('ProductVersion'))", &vs) >= 1
                    && vr.nrows > 0) {
                    const char* v = dat_result_cell(&vr, 0, 0);
                    db->majorVersion = dat_ver_major(v);
                }
                dat_result_reset(&vr);
            }
            /* Encrypted or not, asked of the server rather than read from the request:
               sys.dm_exec_connections answers on 2008-up and does not exist on 2000,
               which leaves encryptedOn at -1 so the sentence says the server would not
               say, rather than guessing. */
            {
                dat_result er; memset(&er, 0, sizeof er);
                dat_setlist es; dat_sets_one(&es, &er);
                db->encryptedOn = -1;
                if (sql_tds_exec(db,
                        "SELECT encrypt_option FROM sys.dm_exec_connections "
                        "WHERE session_id = @@SPID", &es) >= 1 && er.nrows > 0) {
                    const char* e = dat_result_cell(&er, 0, 0);
                    db->encryptedOn = (e && !strcmp(e, "TRUE")) ? 1 : 0;
                }
                dat_result_reset(&er);
                /* A 2000 server refusing that view is not a fault worth reporting to
                   someone who only asked to be connected. */
                db->lastErr[0] = 0;
            }
            /* Where the connection landed. The login packet carried the database
               name and dbuse() re-asked it for servers that drop it, but the
               toolbar's box and the status sentence read curDb, and a connection
               that named a database should land its label there too. Asked of the
               server rather than copied from the request - DB_NAME() exists on
               every generation, 2000 included - so a server that opened
               somewhere else than asked says where it really is. */
            {
                dat_result dr; memset(&dr, 0, sizeof dr);
                dat_setlist ds; dat_sets_one(&ds, &dr);
                if (sql_tds_exec(db, "SELECT DB_NAME()", &ds) >= 1 && dr.nrows > 0) {
                    const char* landed = dat_result_cell(&dr, 0, 0);
                    if (landed && landed[0])
                        snprintf(db->curDb, sizeof db->curDb, "%s", landed);
                }
                dat_result_reset(&dr);
                /* The question is ours, not the server's news: its answer or its
                   refusal both leave the Messages pane as it was. */
                db->lastErr[0] = 0;
            }
            /* The database the connect named is the database the session ends in:
               the login packet carried the name and dbuse re-asked it, but a
               server that honours neither would leave the session somewhere else
               while the dialog, the saved record and the toolbar all say the asked
               name. USE [name] as its own batch - the executor and the spelling the
               toolbar's pick goes through - and a refusal fails the connect, said,
               not swallowed.
               The connection carries its mark here, before the guarantee runs:
               dat_db_land (and the executor under it) works on a connected
               connection, and a fresh one only earns that mark after the switch
               below - without the mark the guarantee is a no-op on every fresh
               connect, and a server that honours neither the login record nor
               dbuse leaves the session wherever its default says while every
               label in the window says the asked name. */
            db->connected = 1;
            if (ci->database[0] && dat_db_land(db, ci->database, err, errSz) != 0) {
                dat_db_close(db);
                return -1;
            }
            break;
        }
#endif
#ifndef DAT_WITH_TDS
        case DB_TSQL:
            /* Only reachable in a build with no SQL Server driver. The dialog let the
               choice be made, so the sentence names what is missing: "unknown backend"
               leaves the user with nothing to correct. */
            if (err && errSz)
                snprintf(err, errSz, "this build has no SQL Server backend");
            return -1;
#endif
        default:
            if (err && errSz) snprintf(err, errSz, "unknown backend");
            return -1;
    }
    db->connected = 1;
    return 0;
}


void dat_db_close(dat_db* db) {
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE && db->impl) sqlite3_close((sqlite3*)db->impl);
#endif
#ifdef DAT_WITH_TDS
    if (db->kind == DB_TSQL && db->impl) dbclose((DBPROCESS*)db->impl);
#endif
    db->impl = NULL;
    db->connected = 0;
    /* The connection is gone and the slot it lived in may be handed to another
       one. dat_db_open already zeroed its own copy of the password; this is the
       second wipe, for a record that was built by hand or reopened over a slot
       that still carried one. */
    dat_db_scrub(db->ci.password, sizeof db->ci.password);
}


int sql_exec_batch(dat_db* db, const char* sql, dat_setlist* out) {
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE) return sql_sqlite_exec(db, sql, out);
#endif
#ifdef DAT_WITH_TDS
    if (db->kind == DB_TSQL) return sql_tds_exec(db, sql, out);
#endif
    return -1;
}


int sql_send_batch(dat_db* db, const char* text, dat_setlist* out) {
    static ng_str inf;            /* grows once and is reused; held by a static, so not a leak */
    if (dat_sql_infer_semi(text, strlen(text), dat_db_dialect(db), &inf))
        return sql_exec_batch(db, inf.s, out);
    return sql_exec_batch(db, text, out);
}


int dat_db_use_name(const char* text, char* out, int outSz) {
    if (!text || !out || outSz < 1) return 0;
    out[0] = 0;
    int found = 0;
    const char* p = text;
    while (*p) {
        const char* eol = p;
        while (*eol && *eol != '\n') eol++;
        const char* q = p;
        while (*q == ' ' || *q == '\t' || *q == '\r') q++;
        /* USE, either case, and the whole word: USELESS is a name, not a switch */
        if (q[0] == 'U' || q[0] == 'u') {
            char u = q[1], e = q[2], c = q[3];
            if ((u == 'S' || u == 's') && (e == 'E' || e == 'e') &&
                (c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ';')) {
                char name[NG_NAME_MAX];
                int n = 0;
                const char* r = q + 3;
                while (*r == ' ' || *r == '\t') r++;
                if (*r == '[') {                       /* [My Db]: to the close bracket */
                    r++;
                    while (*r && *r != ']' && n < (int)sizeof name - 1) name[n++] = *r++;
                    if (n) { name[n] = 0; found = 1; }
                } else if (*r == '"' || *r == '\'') { /* "My Db": to the matching quote */
                    char qq = *r++;
                    while (*r && *r != qq && n < (int)sizeof name - 1) name[n++] = *r++;
                    if (n) { name[n] = 0; found = 1; }
                } else {                              /* bare: to the end of the word */
                    while (*r && *r != ' ' && *r != '\t' && *r != '\r' && *r != '\n' &&
                           *r != ';' && n < (int)sizeof name - 1) name[n++] = *r++;
                    if (n) { name[n] = 0; found = 1; }
                }
                if (found) {                          /* the last USE line wins */
                    int room = outSz - 1;
                    if (n < room) room = n;
                    memcpy(out, name, (size_t)room);
                    out[room] = 0;
                }
            }
        }
        if (!*eol) break;
        p = eol + 1;
    }
    return found;
}


void dat_db_use_sql(const char* name, char* out, int outSz) {
    if (!out || outSz < 1) return;
    out[0] = 0;
    if (!name || !name[0]) return;
    /* "USE [" + the name (a ']' doubled) + "]" has to fit whole: a name that
       cannot is left out rather than cut in the middle of a bracket */
    int need = 6;
    for (const char* p = name; *p; p++) need += (*p == ']' ? 2 : 1);
    if (need > outSz) return;
    int k = 0;
    out[k++] = 'U'; out[k++] = 'S'; out[k++] = 'E'; out[k++] = ' '; out[k++] = '[';
    for (const char* p = name; *p; p++) {
        if (*p == ']') out[k++] = ']';
        out[k++] = *p;
    }
    out[k++] = ']'; out[k] = 0;
}


int dat_db_exec(dat_db* db, const char* sql, dat_setlist* out) {
    if (!db->connected) {
        dat_result* r = dat_sets_next(out);
        if (r) {
            r->isError = 1;
            snprintf(r->msg, sizeof(r->msg), "Not connected.");
        }
        return out->n;
    }
    if (!sql) return -1;
    const size_t len = strlen(sql);
    /* 12 KB of tokenizer working set, static for the same reason the execution buffers
       in ui_execute are: one script at a time is what a console is, nothing re-enters. */
    static dat_sql_scan g;
    dat_sql_scan_begin(&g, sql, len, dat_db_dialect(db));
    /* The script's last chunk needs no copy: it already ends in the byte that ends a
       string, so the no-separator case is one call and no allocation, as before
       separators existed. */
    size_t start = 0;
    int lineBase = 0;                 /* the line this batch starts on, 0-based, in the script */
    char useName[NG_NAME_MAX];        /* the database a USE batch points at, if it is one */
    for (;;) {
        size_t at = len, next = len;
        int send = 1, bad = 0, found = dat_sql_scan_exec_next(&g, &at, &next, &send, &bad);
        if (!found) { at = len; next = len; send = 1; }
        /* Two separators in a row leave a piece of nothing between them; a batch with
           nothing in it is not sent - an empty send is a question nobody wrote. */
        int blank = 1;
        for (size_t k = start; k < at; k++) if (!ng_is_space(sql[k])) { blank = 0; break; }
        int first = out->n;
        if (at > start && !blank) {
            const char* text = sql + start;
            char* copy = NULL;
            if (at < len) {
                copy = (char*)malloc(at - start + 1);
                if (copy) { memcpy(copy, sql + start, at - start); copy[at - start] = 0; }
                text = copy;         /* out of memory: see below */
            }
            if (text) {
                for (int k = 0; k < send; k++) {
                    if (sql_send_batch(db, text, out) < 0) { free(copy); return -1; }
                    if (out->stopped) break;
                }
                sql_batch_lines(out, first, lineBase);
                /* A USE the engine answered without an error switched the database
                   this connection is in: the name is remembered for the toolbar's
                   label, which reads curDb. A refused USE leaves the old name. */
                if (dat_db_use_name(text, useName, (int)sizeof useName)) {
                    int useErr = 0;
                    for (int k = first; k < out->n; k++) if (out->r[k].isError) useErr = 1;
                    if (!useErr) {
                        snprintf(db->curDb, sizeof db->curDb, "%s", useName);
                        /* The server's word, not the request's: the same question the
                           connect asks of itself before its guarantee runs, asked again
                           after the switch. One mechanism for every door - the toolbar's
                           pick, a script's USE line and the connect-time guarantee all
                           land here - so no label in the window can outrun the session
                           it claims to be in. A server that answers a different name has
                           not switched: curDb follows the server and the batch says so,
                           which fails the guarantee and reddens the switch. A server that
                           does not answer is
                           left with the name it was given. */
                        static dat_setlist conf;
                        dat_sets_clear(&conf);
                        if (sql_send_batch(db, "SELECT DB_NAME()", &conf) >= 1 &&
                            conf.n > 0 && conf.r[0].isResult && conf.r[0].nrows > 0) {
                            const char* real = dat_result_cell(&conf.r[0], 0, 0);
                            if (real && real[0] && strcmp(real, useName)) {
                                snprintf(db->curDb, sizeof db->curDb, "%s", real);
                                dat_result* r = dat_sets_next(out);
                                if (r) {
                                    r->isError = 1;
                                    snprintf(r->msg, sizeof(r->msg),
                                             "The server did not switch to '%s': the session is in '%s'.",
                                             useName, real);
                                }
                            }
                        }
                        dat_sets_clear(&conf);
                    }
                }
            } else {
                /* No room to cut the script: send the rest whole rather than nothing -
                   the first batch's answers are worth more than the boundary that could
                   not be made - and say why in the messages. */
                if (sql_send_batch(db, sql + start, out) < 0) return -1;
                sql_batch_lines(out, first, lineBase);
                dat_result* r = dat_sets_next(out);
                if (r) {
                    r->isError = 1;
                    snprintf(r->msg, sizeof(r->msg),
                             "This program could not hold the script to cut it at GO; the rest was sent as one batch.");
                }
                free(copy);
                break;
            }
            free(copy);
        }
        if (bad) {
            dat_result* r = dat_sets_next(out);
            if (r) {
                r->isError = 1;
                r->errLine = lineBase + 1 + sql_newlines(sql, start, at);
                snprintf(r->msg, sizeof(r->msg),
                         "GO must be followed by a positive integer from 1 to %d; the batch was sent once.",
                         DAT_GO_MAX_SEND);
            }
        }
        if (out->stopped || !found) break;
        lineBase += sql_newlines(sql, start, next);
        /* The loop cannot spin: `next` is past the separator word and `at` never comes
           before this batch's start, so every turn moves the next batch forward by at
           least the two letters of the word. A spinning loop here would freeze the window. */
        start = next;
    }
    return out->n;
}


int dat_db_land(dat_db* db, const char* dbname, char* err, int errSz) {
    if (!db || !db->connected) return 0;
    if (!dbname || !dbname[0]) return 0;
    /* Already in the database that was asked for: there is nothing to switch. */
    if (db->curDb[0] && !strcmp(db->curDb, dbname)) return 0;
    char sql[NG_NAME_MAX + 16];
    dat_db_use_sql(dbname, sql, (int)sizeof sql);
    /* A name that cannot be bracketed whole is not cut: the connection keeps
       where it is, and the label that reads curDb says where that is. */
    if (!sql[0]) return 0;
    /* static, like ui_db_use's: one execution at a time is what a console is. */
    static dat_setlist sets;
    dat_sets_clear(&sets);
    int n = dat_db_exec(db, sql, &sets);
    if (n < 0) n = 0;
    int refused = 0;
    char msg[NG_MSG_MAX] = "";
    for (int i = 0; i < n; i++)
        if (sets.r[i].isError && !refused) {
            refused = 1;
            snprintf(msg, sizeof msg, "%s", sets.r[i].msg[0] ? sets.r[i].msg : "Query error.");
        }
    dat_sets_clear(&sets);
    if (refused) {
        /* The refusal is the connect's failure, said: a connection that is not in
           the database that was asked for is not a success wearing a green label. */
        if (err && errSz) snprintf(err, errSz, "Cannot use database %s.\n%s", dbname, msg);
        return -1;
    }
    return 0;
}


int dat_db_catalog(dat_db* db, dat_obj* root) {
    if (!db->connected) return 0;
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE) return sql_sqlite_catalog(db, root);
#endif
#ifdef DAT_WITH_TDS
    if (db->kind == DB_TSQL) return sql_tds_catalog(db, root);
#endif
    return 0;
}


int dat_db_expand(dat_db* db, dat_obj* node) {
    if (!db->connected || node->loaded) return 0;
    node->loaded = 1;
#ifdef DAT_WITH_SQLITE
    if (db->kind == DB_SQLITE) return sql_sqlite_expand(db, node);
#endif
#ifdef DAT_WITH_TDS
    if (db->kind == DB_TSQL) return sql_tds_expand(db, node);
#endif
    return 0;
}


void dat_db_sql_select_top(ng_str* out, const char* database, const char* schema, const char* table, int dialect, int top) {
    if (dialect == NG_DIALECT_TSQL) {
        ng_str_printf(out, "SELECT TOP %d * FROM ", top);
        /* [db].[schema].[table]: every part the node carries, each bracketed and
           the empty ones left out - a tree node that knows no database still reads
           [schema].[table], never [].[] */
        if (database && database[0]) { dat_quote_ident(out, database, dialect); ng_str_putc(out, '.'); }
        if (schema && schema[0])     { dat_quote_ident(out, schema, dialect); ng_str_putc(out, '.'); }
        dat_quote_ident(out, table, dialect);
        ng_str_putc(out, ';');
    } else ng_str_printf(out, "SELECT * FROM %s LIMIT %d;", table, top);
}


void sql_placeholder(ng_str* out, const char* name, const char* type) {
    char last = '_';                  /* the prompt opens with one, and the name ends with one */
    ng_str_putc(out, '_');
    for (const char* p = name; *p; p++) {
        char c = ng_word_is(*p) ? *p : '_';
        if (c == '_' && last == '_') continue;
        ng_str_putc(out, c); last = c;
    }
    if (type && type[0]) {
        if (last != '_') { ng_str_putc(out, '_'); last = '_'; }
        for (const char* p = type; *p; p++) {
            char c = ng_word_is(*p) ? *p : '_';
            if (c == '_' && last == '_') continue;
            ng_str_putc(out, c); last = c;
        }
    }
    if (last != '_') ng_str_putc(out, '_');
}


void dat_db_sql_template(ng_str* out, int kind) {
    if (kind == SQL_TMPL_CREATE) {
        ng_str_puts(out, "CREATE TABLE " SQL_PH_TABLE "\n"
                            "(\n"
                            "    " SQL_PH_COL " " SQL_PH_TYPE " NOT NULL,\n"
                            "    " SQL_PH_COL " " SQL_PH_TYPE " NULL\n"
                            ");\n");
    } else if (kind == SQL_TMPL_UPDATE) {
        ng_str_puts(out, "UPDATE " SQL_PH_TABLE "\n"
                            "SET\n"
                            "    " SQL_PH_COL " = " SQL_PH_VAL "\n"
                            "WHERE\n"
                            "    " SQL_PH_COL " = " SQL_PH_VAL ";\n");
    } else if (kind == SQL_TMPL_DROP) {
        ng_str_puts(out, "DROP TABLE " SQL_PH_TABLE ";\n");
    } else if (kind == SQL_TMPL_PROC) {
        /* The stored procedure's shape: the name is the prompt, and the body is
           the two lines every procedure opens with - no count, and the room to
           write in. SQL Server 2000 takes it as it stands. */
        ng_str_puts(out, "CREATE PROCEDURE " SQL_PH_NAME "\n"
                            "AS\n"
                            "BEGIN\n"
                            "    SET NOCOUNT ON;\n"
                            "END\n");
    } else if (kind == SQL_TMPL_FUNC) {
        /* The scalar user-defined function's shape: a parameter (name and type
           as prompts, the way CREATE TABLE spells its columns), the return type,
           and a body that returns something - the prompt is where the something
           goes. A scalar function's RETURN takes one value, and a parenthesised
           SELECT is how the server reads one. SQL Server 2000 takes it as it
           stands. */
        ng_str_puts(out, "CREATE FUNCTION " SQL_PH_NAME "\n"
                            "(\n"
                            "    " SQL_PH_COL " " SQL_PH_TYPE "\n"
                            ")\n"
                            "RETURNS " SQL_PH_TYPE "\n"
                            "AS\n"
                            "BEGIN\n"
                            "    RETURN (SELECT " SQL_PH_VAL ");\n"
                            "END\n");
    }
}


void dat_db_sql_modify_fallback(ng_str* out, int kind) {
    /* One line saying why the text is not the object's own, then the fresh
       CREATE shape underneath it: the person reading the window learns that the
       definition did not come back and what stands in its place, without the
       menu having to explain twice. */
    ng_str_puts(out, "-- The server would not give the definition of this object (permissions, or a server too old to answer); the shape below is a fresh skeleton.\n");
    dat_db_sql_template(out, kind);
}


const dat_obj* dat_script_cols(const dat_obj* t) {
    for (int i = 0; i < t->nchild; i++) if (t->child[i]->kind == OK_COLUMNS) return t->child[i];
    return NULL;
}


void dat_script_target(ng_str* out, const dat_obj* t, int dialect) {
    /* TSQL names the database too when the node carries one: every query the tree
       generates reads [db].[schema].[table], whatever menu produced it. SQLite keeps
       its bare [schema].[name]; its tree carries no database worth spelling out. */
    if (dialect == NG_DIALECT_TSQL && t->database[0]) { dat_quote_ident(out, t->database, dialect); ng_str_putc(out, '.'); }
    if (t->schema[0]) { dat_quote_ident(out, t->schema, dialect); ng_str_putc(out, '.'); }
    dat_quote_ident(out, t->name, dialect);
}


void dat_db_sql_script_as(ng_str* out, const dat_obj* t,
                                                    int kind, int dialect) {
    const dat_obj* cols = dat_script_cols(t);
    int ncol = cols ? cols->nchild : 0;

    if (kind == SQL_SCRIPT_TOP100 || kind == SQL_SCRIPT_ALL) {
        if (dialect == NG_DIALECT_TSQL) {
            if (kind == SQL_SCRIPT_TOP100) { ng_str_puts(out, "SELECT TOP 100 * FROM "); }
            else ng_str_puts(out, "SELECT * FROM ");
        } else {
            ng_str_puts(out, "SELECT * FROM ");
        }
        dat_script_target(out, t, dialect);
        if (dialect != NG_DIALECT_TSQL && kind == SQL_SCRIPT_TOP100) ng_str_puts(out, " LIMIT 100");
        ng_str_puts(out, ";\n");
        return;
    }

    if (ncol == 0) {          /* columns never loaded: script what we can see */
        if (kind == SQL_SCRIPT_SELECT) { ng_str_puts(out, "SELECT * FROM "); dat_script_target(out, t, dialect); ng_str_puts(out, ";\n"); }
        else ng_str_puts(out, "-- Expand the table node so its columns are known before scripting it.\n");
        return;
    }

    switch (kind) {
        case SQL_SCRIPT_SELECT:
            ng_str_puts(out, "SELECT ");
            for (int i = 0; i < ncol; i++) {
                if (i) ng_str_puts(out, ", ");
                dat_quote_ident(out, cols->child[i]->name, dialect);
            }
            ng_str_puts(out, " FROM ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, ";\n");
            break;
        case SQL_SCRIPT_INSERT:
            ng_str_puts(out, "INSERT INTO ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, " (");
            for (int i = 0; i < ncol; i++) {
                if (i) ng_str_puts(out, ", ");
                dat_quote_ident(out, cols->child[i]->name, dialect);
            }
            ng_str_puts(out, ") VALUES (");
            for (int i = 0; i < ncol; i++) {
                if (i) ng_str_puts(out, ", ");
                sql_placeholder(out, cols->child[i]->name,
                                cols->child[i]->detail[0] ? cols->child[i]->detail : "int");
            }
            ng_str_puts(out, ");\n");
            break;
        case SQL_SCRIPT_UPDATE:
            ng_str_puts(out, "UPDATE ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, "\nSET\n");
            for (int i = 0; i < ncol; i++) {
                const dat_obj* c = cols->child[i];
                if (i) ng_str_puts(out, ",\n");
                ng_str_puts(out, "    ");
                dat_quote_ident(out, c->name, dialect);
                ng_str_puts(out, " = ");
                sql_placeholder(out, c->name, c->detail[0] ? c->detail : "int");
            }
            ng_str_puts(out, "\nWHERE\n    ");
            sql_placeholder(out, cols->child[0]->name,
                            cols->child[0]->detail[0] ? cols->child[0]->detail : "int");
            ng_str_printf(out, " = @%s;\n", cols->child[0]->name);
            break;
        case SQL_SCRIPT_DELETE:
            ng_str_puts(out, "DELETE FROM ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, "\nWHERE\n    ");
            sql_placeholder(out, cols->child[0]->name,
                            cols->child[0]->detail[0] ? cols->child[0]->detail : "int");
            ng_str_printf(out, " = @%s;\n", cols->child[0]->name);
            break;
        default: break;
    }
}


int dat_db_create_to_alter(ng_str* out, const char* text) {
    /* The whitespace the text carries before the word is the text's own and stays;
       ALTER takes the word's place. ng_is_space does not cover \n, so the skip and
       the after-word check spell the whitespace out. */
    const char* p = text;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    for (int i = 0; i < 6; i++)
        if (ng_tolower_ascii(p[i]) != "create"[i]) return 0;
    char after = p[6];
    if (after != ' ' && after != '\t' && after != '\r' && after != '\n') return 0;
    ng_str_add(out, text, (size_t)(p - text));
    ng_str_puts(out, "ALTER");
    ng_str_puts(out, p + 6);
    return 1;
}


int dat_db_object_definition(dat_db* db, const dat_obj* o, ng_str* out) {
    if (!db || !db->connected || !o) return 0;
    if (db->kind == DB_SQLITE) {
        /* The one object SQLite keeps a definition for is the view: sqlite_master
           carries its CREATE VIEW text, the whole of it in one cell - SQLite's
           text cells are not bounded the way a TSQL grid cell is, so a long body
           arrives whole. Nothing else is asked: SQLite keeps no stored procedures,
           and a table carries no definition text to give. */
        if (o->kind != OK_VIEW) return 0;
        /* The database the view belongs to rides in fqn, the way the catalogue
           wrote it; "main" is the file's own database, the usual case. */
        const char* dbc = o->fqn[0] ? o->fqn : "main";
        ng_str qq; ng_str_init(&qq);
        ng_str_printf(&qq, "SELECT sql FROM \"%s\".sqlite_master WHERE type = 'view' AND name = '", dbc);
        /* the name as a literal, its quotes doubled - the step the TSQL branch
           takes for the same statement's identifier */
        for (const char* p = o->name; *p; p++) {
            ng_str_putc(&qq, *p);
            if (*p == '\'') ng_str_putc(&qq, '\'');
        }
        ng_str_puts(&qq, "';");
        dat_setlist s; dat_sets_init(&s);
        ng_str text; ng_str_init(&text);
        int got = 0;
        if (dat_db_exec(db, ng_str_c(&qq), &s) >= 1) {
            dat_result* r = dat_sets_answer(&s);
            if (r && r->nrows > 0) {
                const char* d = dat_result_cell(r, 0, 0);
                if (d[0]) { ng_str_puts(&text, d); got = 1; }
            }
        }
        dat_sets_free(&s);
        ng_str_free(&qq);
        /* The window's script says ALTER, not the CREATE sqlite_master carries:
           the same leading-word rewrite the TSQL branch rides. A row that leads
           with no CREATE word is not a view definition this program can rewrite,
           and the caller's skeleton stands in. */
        if (!got || !dat_db_create_to_alter(out, ng_str_c(&text))) {
            ng_str_free(&text);
            return 0;
        }
        ng_str_free(&text);
        return 1;
    }
    /* Procedures and functions live on SQL Server: a SQLite connection grows no
       object nodes to ask about, and the menu never offers the item there. */
    if (db->kind != DB_TSQL) return 0;
    /* [db].[schema].[name], spelled twice: each part bracketed as dat_quote_ident
       brackets it, the empty parts skipped as dat_script_target skips them -
       [name] alone, never [].name - and every quote doubled for the string
       literal the statement carries the pair in, the two steps tds_oid_ident
       takes for the column query. The bracketed spelling without the doubling
       stands by for the header the synthesized path writes.

       The database part comes FIRST: sp_helptext given only [schema].[name]
       resolves in the connection's current database, so an object in another
       database is missed - or, when another database holds a same-named
       object, the wrong one's text is answered. The part
       is the node's own database - what fqn carries, the way the catalogue
       writes it - and when the node carries none, the connection's current
       database (curDb, the database a USE last moved the session to, and where
       DB_NAME() says the connection landed when none was), and "master" when
       even that is empty, the fallback the column query's three-part literal
       takes.

       And the three-part literal alone does not fetch: sp_helptext answers only
       names that resolve in the
       session's CURRENT database, and a name from any other one comes back as
       nothing at all - no rows and no error. The literal
       therefore rides a batch that switches the session's place for the ask and
       puts it back: USE [the node's database], EXEC sp_helptext '[the three
       parts]', USE [the database the connection was in]. Neither the session
       nor curDb moves - the restore is the database the connection was already
       in, and it is the last USE line, which is the one dat_db_exec's switch
       detection reads and the DB_NAME() it asks after the batch confirms, so
       the toolbar's label stays true and no result is reddened. A database the
       server does not know refuses the USE and leaves the session where it was;
       the ask then answers nothing and the caller's skeleton stands in. */
    const char* dbc = o->fqn[0] ? o->fqn
                      : (db->curDb[0] ? db->curDb : "master");
    const char* parts[3] = { dbc, o->schema, o->name };
    ng_str lit, ident, part; ng_str_init(&lit); ng_str_init(&ident); ng_str_init(&part);
    for (int i = 0; i < 3; i++) {
        const char* p = parts[i];
        if (!p[0]) continue;
        if (lit.len) { ng_str_putc(&lit, '.'); ng_str_putc(&ident, '.'); }
        /* dat_quote_ident adds to the string it is given: the part is emptied
           before each name, or the second part would carry the first's brackets
           into the statement. */
        ng_str_clear(&part);
        dat_quote_ident(&part, p, NG_DIALECT_TSQL);
        const char* q = part.s ? part.s : p;
        for (; *q; q++) {
            ng_str_putc(&ident, *q);
            if (*q == '\'') ng_str_putc(&lit, '\'');
            ng_str_putc(&lit, *q);
        }
    }
    ng_str_free(&part);
    /* sp_helptext, not OBJECT_DEFINITION: 2000
       has no OBJECT_DEFINITION, and on 2005 and after the definition is one cell
       the cell cannot hold. sp_helptext answers on both, in chunks of about 255
       characters, one row each; the chunks are concatenated, and they carry the
       text's own newlines, so no separator is added between them.
       The statement is assembled with puts rather than printf: ng_str_printf
       formats into a 512-byte buffer, and the three-part literal - three
       bracketed names of up to NG_NAME_MAX each, quotes doubled - can run past
       that.
       One statement per line: the switch detection dat_db_exec runs over the
       batch reads USE lines, and a line it cannot see is a line it cannot
       confirm. */
    const char* cur = db->curDb[0] ? db->curDb : "master";
    ng_str useIn, useBack; ng_str_init(&useIn); ng_str_init(&useBack);
    dat_quote_ident(&useIn, dbc, NG_DIALECT_TSQL);
    dat_quote_ident(&useBack, cur, NG_DIALECT_TSQL);
    ng_str qq; ng_str_init(&qq);
    ng_str_puts(&qq, "USE ");
    ng_str_puts(&qq, ng_str_c(&useIn));
    ng_str_putc(&qq, '\n');
    ng_str_puts(&qq, "EXEC sp_helptext '");
    ng_str_puts(&qq, ng_str_c(&lit));
    ng_str_puts(&qq, "'\nUSE ");
    ng_str_puts(&qq, ng_str_c(&useBack));
    ng_str_free(&useIn);
    ng_str_free(&useBack);
    /* The same synchronous executor the toolbar's queries ride (which reaches the
       TDS machinery the catalogue itself uses through sql_send_batch): one batch,
       every row of its one answer read the way the catalogue reads its answers. */
    dat_setlist s; dat_sets_init(&s);
    ng_str text; ng_str_init(&text);
    int got = 0;
    if (dat_db_exec(db, ng_str_c(&qq), &s) >= 1) {
        dat_result* r = dat_sets_answer(&s);
        if (r) {
            for (int row = 0; row < r->nrows; row++) {
                const char* d = dat_result_cell(r, row, 0);
                if (d[0]) { ng_str_puts(&text, d); got = 1; }
            }
        }
    }
    dat_sets_free(&s);
    ng_str_free(&qq);
    ng_str_free(&lit);
    if (!got) { ng_str_free(&text); ng_str_free(&ident); return 0; }
    /* The window's script says ALTER, not the CREATE the server carries: the
       leading word rewritten where the text leads with one, a synthesized
       ALTER PROCEDURE|FUNCTION [schema].[name] + AS over the head where it does
       not. */
    if (!dat_db_create_to_alter(out, ng_str_c(&text))) {
        /* The head the text lacks: a view's ALTER names the view and carries its
           SELECT after the AS, the way the CREATE it answers to does. */
        const char* word = o->kind == OK_FUNC ? "FUNCTION"
                         : (o->kind == OK_VIEW ? "VIEW" : "PROCEDURE");
        ng_str_printf(out, "ALTER %s %s\nAS\n", word, ng_str_c(&ident));
        ng_str_puts(out, ng_str_c(&text));
    }
    ng_str_free(&text);
    ng_str_free(&ident);
    return 1;
}


/* The raw column list a key or index node carries between the brackets of its
   detail: "PRIMARY KEY (a, b)", "UNIQUE (a)" and "INDEX (a, b)" answer with
   "a, b". A foreign key's detail carries the reference shape instead and
   answers 0 - dat_key_fk_src reads that one. The detail is the catalogue's own
   answer for the node, the same contract dat_col_type keeps with a column's
   detail. 0 when the detail carries no bracket pair to read. */
static int dat_key_cols_src(char* buf, size_t n, const dat_obj* k) {
    const char* d = k->detail;
    const char* open = strchr(d, '(');
    if (!open) return 0;
    const char* close = strrchr(d, ')');
    if (close <= open) return 0;
    size_t len = (size_t)(close - open - 1);
    if (!n) return 0;
    if (len >= n) len = n - 1;
    memcpy(buf, open + 1, len);
    buf[len] = 0;
    return buf[0] != 0;
}

/* The three parts of a foreign key node's detail - "FOREIGN KEY (a)
   REFERENCES other(b)": the local columns between "FOREIGN KEY (" and
   ") REFERENCES", the referenced table between "REFERENCES " and the bracket
   that follows it, the referenced columns inside that bracket. 0 when any
   part is missing; the script leaves such a node out rather than write a
   fragment that cannot parse. */
static int dat_key_fk_src(char* lcols, size_t ln, char* tab, size_t tn,
                          char* rcols, size_t rn, const dat_obj* k) {
    const char* fk = strstr(k->detail, "FOREIGN KEY (");
    if (!fk) return 0;
    fk += strlen("FOREIGN KEY (");
    const char* ref = strstr(fk, ") REFERENCES ");
    if (!ref) return 0;
    const char* tabstart = ref + strlen(") REFERENCES ");
    const char* open = strchr(tabstart, '(');
    if (!open) return 0;
    const char* close = strrchr(open, ')');
    if (!close) return 0;
    if (!ln || !tn || !rn) return 0;
    size_t len = (size_t)(ref - fk);
    if (len >= ln) len = ln - 1;
    memcpy(lcols, fk, len);
    lcols[len] = 0;
    len = (size_t)(open - tabstart);
    if (len >= tn) len = tn - 1;
    memcpy(tab, tabstart, len);
    tab[len] = 0;
    len = (size_t)(close - open - 1);
    if (len >= rn) len = rn - 1;
    memcpy(rcols, open + 1, len);
    rcols[len] = 0;
    return lcols[0] && tab[0] && rcols[0];
}

/* Whether a key node carries enough for the CREATE TABLE to write it: a
   foreign key must answer the three parts, any other key a bracket pair.
   Asked before the line is written and again to count the lines, so the
   skeleton never leaves a dangling comma over a node it could not read. */
static int dat_key_scriptable(const dat_obj* k) {
    char raw[NG_NAME_MAX], a[NG_NAME_MAX], b[NG_NAME_MAX], c[NG_NAME_MAX];
    if (k->flags & OKF_FOREIGN)
        return dat_key_fk_src(a, sizeof a, b, sizeof b, c, sizeof c, k);
    return dat_key_cols_src(raw, sizeof raw, k);
}

/* A raw column list - "a, b" as the catalogue's detail carries it - quoted
   and comma-joined for the dialect: dat_quote_ident per name, brackets on SQL
   Server, quotes on SQLite. A name longer than the buffer takes what fits.
   0 when the list holds no name at all. */
static int dat_key_cols_quoted(ng_str* out, const char* list, int dialect) {
    int any = 0;
    const char* p = list;
    while (*p) {
        const char* comma = strchr(p, ',');
        const char* end = comma ? comma : p + strlen(p);
        size_t len = (size_t)(end - p);
        while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
        const char* start = p;
        while (len && (*start == ' ' || *start == '\t')) { start++; len--; }
        if (len) {
            char nm[NG_NAME_MAX];
            size_t cpy = len < sizeof(nm) - 1 ? len : sizeof(nm) - 1;
            memcpy(nm, start, cpy);
            nm[cpy] = 0;
            if (any) ng_str_puts(out, ", ");
            dat_quote_ident(out, nm, dialect);
            any = 1;
        }
        if (!comma) break;
        p = comma + 1;
    }
    return any;
}

void dat_db_sql_create(ng_str* out, const dat_obj* t, int dialect) {
    /* The CREATE TABLE for the table itself: the target every statement the
       tree generates reads - [db].[schema].[table] on SQL Server, the bare
       [schema].[name] on SQLite - with no USE batch over the head. The folder's
       template carries no database to name, but a table does, and the statement
       is about that table where it lives. Each column is the catalogue's type
       with its size - dat_col_type strips the trailing note - over the
       column's own nullability, the fact the flag carries (a primary key is
       not nullable, so it reads "not null"). The keys and indexes follow the
       columns: the constraint lines (PRIMARY KEY / FOREIGN KEY / UNIQUE) come
       from the Keys folder, the CREATE INDEX statements from the Indexes
       folder - both loaded into the catalogue by the table's own expand, the
       same lazy ask the columns ride. A constraint carries the server's own
       name on SQL Server, so the script re-creates what the server holds,
       named as it is named; SQLite names no constraint, so its lines are bare.
       A node whose detail the skeleton cannot read is left out rather than
       written as a fragment that cannot parse. */
    const dat_obj* cols = dat_script_cols(t);
    const dat_obj* keys = NULL;
    const dat_obj* idxs = NULL;
    for (int i = 0; i < t->nchild; i++) {
        if (t->child[i]->kind == OK_KEYS) keys = t->child[i];
        else if (t->child[i]->kind == OK_INDEXES) idxs = t->child[i];
    }
    int ncol = cols ? cols->nchild : 0;
    int nkey = 0;
    for (int i = 0; i < (keys ? keys->nchild : 0); i++)
        if (dat_key_scriptable(keys->child[i])) nkey++;
    ng_str_puts(out, "CREATE TABLE ");
    dat_script_target(out, t, dialect);
    ng_str_puts(out, "(\n");
    int total = ncol + nkey;
    for (int i = 0; i < ncol; i++) {
        const dat_obj* c = cols->child[i];
        ng_str_puts(out, "    ");
        dat_quote_ident(out, c->name, dialect);
        ng_str_putc(out, ' ');
        dat_col_type(out, c);
        ng_str_puts(out, (c->flags & OKF_NULLABLE) ? " null" : " not null");
        ng_str_puts(out, (i + 1 < total) ? ",\n" : "\n");
    }
    for (int i = 0; i < (keys ? keys->nchild : 0); i++) {
        const dat_obj* k = keys->child[i];
        if (!dat_key_scriptable(k)) continue;
        ng_str line; ng_str_init(&line);
        char raw[NG_NAME_MAX];
        if (k->flags & OKF_FOREIGN) {
            char lc[NG_NAME_MAX], rt[NG_NAME_MAX], rc[NG_NAME_MAX];
            if (dat_key_fk_src(lc, sizeof lc, rt, sizeof rt, rc, sizeof rc, k)) {
                if (dialect == NG_DIALECT_TSQL && k->name[0]) {
                    ng_str_puts(&line, "CONSTRAINT ");
                    dat_quote_ident(&line, k->name, dialect);
                    ng_str_puts(&line, " ");
                }
                ng_str_puts(&line, "FOREIGN KEY (");
                dat_key_cols_quoted(&line, lc, dialect);
                ng_str_puts(&line, ") REFERENCES ");
                dat_quote_ident(&line, rt, dialect);
                ng_str_puts(&line, "(");
                dat_key_cols_quoted(&line, rc, dialect);
                ng_str_putc(&line, ')');
            }
        } else {
            if (dat_key_cols_src(raw, sizeof raw, k)) {
                if (dialect == NG_DIALECT_TSQL && k->name[0]) {
                    ng_str_puts(&line, "CONSTRAINT ");
                    dat_quote_ident(&line, k->name, dialect);
                    ng_str_puts(&line, " ");
                }
                ng_str_puts(&line, (k->flags & OKF_PRIMARY) ? "PRIMARY KEY (" : "UNIQUE (");
                dat_key_cols_quoted(&line, raw, dialect);
                ng_str_putc(&line, ')');
            }
        }
        if (!line.s || !line.s[0]) { ng_str_free(&line); continue; }
        /* the constraint lines are the tail of the definition: the comma falls
           between them, the last one closes the parenthesis on the next line */
        int last = 1;
        for (int j = i + 1; j < (keys ? keys->nchild : 0); j++)
            if (dat_key_scriptable(keys->child[j])) { last = 0; break; }
        ng_str_puts(out, "    ");
        ng_str_puts(out, ng_str_c(&line));
        ng_str_puts(out, last ? "\n" : ",\n");
        ng_str_free(&line);
    }
    ng_str_puts(out, ");\n");
    /* the indexes after the table: one CREATE INDEX per Indexes-folder node,
       the unique marker where the node carries it */
    for (int i = 0; i < (idxs ? idxs->nchild : 0); i++) {
        const dat_obj* x = idxs->child[i];
        char raw[NG_NAME_MAX];
        if (!dat_key_cols_src(raw, sizeof raw, x)) continue;
        ng_str_puts(out, "CREATE ");
        if (x->flags & OKF_UNIQUE) ng_str_puts(out, "UNIQUE ");
        ng_str_puts(out, "INDEX ");
        dat_quote_ident(out, x->name, dialect);
        ng_str_puts(out, " ON ");
        dat_script_target(out, t, dialect);
        ng_str_puts(out, " (");
        dat_key_cols_quoted(out, raw, dialect);
        ng_str_puts(out, ");\n");
    }
}


void dat_col_type_into(char* buf, size_t n, const dat_obj* c) {
    /* The catalogue's detail carries the type and a trailing note - ", null",
       ", not null", ", PK" - written the same way for every engine. The note is
       a fact the column's own flag carries and the script builders read; the
       tree paints the type alone, and the commented line the ALTER skeleton
       carries reads as a column definition, so the note comes off. The notes
       are matched whole and only at the end, so a declared type that carries a
       comma of its own (SQLite keeps `DECIMAL(10, 2)` as written) survives
       untouched. */
    const char* d = c->detail[0] ? c->detail : "int";
    size_t len = strlen(d);
    static const char* const notes[] = { ", not null", ", PK", ", null" };
    for (int i = 0; i < 3; i++) {
        size_t m = strlen(notes[i]);
        if (len >= m && !strcmp(d + len - m, notes[i])) { len -= m; break; }
    }
    if (!buf || !n) return;
    snprintf(buf, n, "%.*s", (int)len, d);
}

void dat_col_type(ng_str* out, const dat_obj* c) {
    /* The same strip for the script builders: the type into the statement, the
       note left on the node's own detail where a statement needs it. */
    char buf[NG_NAME_MAX];
    dat_col_type_into(buf, sizeof buf, c);
    ng_str_puts(out, buf);
}


void dat_col_size(char* buf, size_t n, const char* type,
                  long maxlen, long precision, long scale) {
    /* The size a catalogue type carries in its own spelling. The match is
       whole and case-folded - ng_icmp - so a type merely resembling a size
       family takes nothing, and the server's own spelling ("nvarchar") and a
       hand-written node's ("NVarChar") read the same. The char and binary
       families take their length; decimal its precision and scale; every other
       type - int, date, text, a user's own alias - takes none. 0 or less takes
       no suffix: the MAX types answer -1 from the catalogue, and a type with no
       size answers nothing at all.

       The length arrives as the catalogue's own - syscolumns.length on 2000,
       sys.columns.max_length on 2005 and after - and those count BYTES for the
       n* types (measured off a probe table: nchar(10) says 20, nvarchar(7)
       says 14), so the n* families halve it back to characters here and say
       nvarchar(50) for the 100 bytes, never the 100.
       A byte count that is odd can only arrive from a hand-written node; the
       halving truncates, the way integer division does. */
    if (!buf || !n) return;
    buf[0] = 0;
    if (!type || !type[0]) return;
    static const char* const len_names[] = {
        "varchar", "char", "varbinary", "binary", "nchar", "nvarchar"
    };
    for (int i = 0; i < 6; i++) {
        if (!ng_icmp(type, len_names[i])) {
            if (maxlen > 0) {
                long len = maxlen;
                if (type[0] == 'n' || type[0] == 'N') len /= 2;
                if (len > 0) snprintf(buf, n, "(%ld)", len);
            }
            return;
        }
    }
    if (!ng_icmp(type, "decimal") || !ng_icmp(type, "numeric")) {
        if (precision > 0) snprintf(buf, n, "(%ld,%ld)", precision, scale);
    }
}


void dat_db_sql_alter_table(ng_str* out, const dat_obj* t, int dialect) {
    /* SQL Server stores no definition text for a table: there is nothing to
       fetch, and the ALTER script is a shape over the table's own name - a GO
       after it on SQL Server, the batch the change is read in - with one
       commented statement per current column underneath, for the person to
       uncomment and edit into the change they want. The columns are lazy:
       the caller asks for them here and now the way ui_script_table_as asks, so
       a table that was never expanded still scripts. SQLite gets the same shape
       with its own quoting; GO is the SQL Server batch separator - the tool's
       word, not the server's (see dat_sql's batch rule) - and SQLite has no
       batches, so it gets none. */
    ng_str_puts(out, "ALTER TABLE ");
    dat_script_target(out, t, dialect);
    ng_str_putc(out, '\n');
    if (dialect == NG_DIALECT_TSQL) ng_str_puts(out, "GO\n");
    const dat_obj* cols = dat_script_cols(t);
    int ncol = cols ? cols->nchild : 0;
    if (ncol == 0) {
        /* Asked for and answered with nothing: the table is gone or renamed since
           the tree was built. */
        ng_str_puts(out, "-- The columns of this table could not be read (dropped or renamed since the tree was built, perhaps); refresh the tree and script it again.\n");
        return;
    }
    /* One commented statement per column, each carrying the type with its size
       and the column's own nullability. SQL Server reads an ALTER COLUMN per
       change; SQLite has none, so each column is a DROP COLUMN followed by an
       ADD COLUMN - the pair the header says outright, because uncommenting it
       re-creates the column and loses its data. */
    if (dialect == NG_DIALECT_TSQL) {
        ng_str_puts(out, "-- The table's current columns as commented ALTER COLUMN lines: uncomment the one you want and edit it.\n");
        for (int i = 0; i < ncol; i++) {
            const dat_obj* c = cols->child[i];
            ng_str_puts(out, "-- ALTER TABLE ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, " ALTER COLUMN ");
            dat_quote_ident(out, c->name, dialect);
            ng_str_putc(out, ' ');
            dat_col_type(out, c);
            ng_str_printf(out, " %s;\n", (c->flags & OKF_NULLABLE) ? "null" : "not null");
        }
    } else {
        ng_str_puts(out, "-- SQLite has no ALTER COLUMN: each column below is a DROP COLUMN followed by an ADD COLUMN - uncommenting the pair re-creates the column and loses its data.\n");
        for (int i = 0; i < ncol; i++) {
            const dat_obj* c = cols->child[i];
            ng_str_puts(out, "-- ALTER TABLE ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, " DROP COLUMN ");
            dat_quote_ident(out, c->name, dialect);
            ng_str_puts(out, ";\n-- ALTER TABLE ");
            dat_script_target(out, t, dialect);
            ng_str_puts(out, " ADD COLUMN ");
            dat_quote_ident(out, c->name, dialect);
            ng_str_putc(out, ' ');
            dat_col_type(out, c);
            ng_str_printf(out, " %s;\n", (c->flags & OKF_NULLABLE) ? "null" : "not null");
        }
    }
}


void dat_db_sql_view_alter_fallback(ng_str* out, const dat_obj* t, int dialect) {
    /* One line saying why the text is not the view's own, then a fresh ALTER VIEW
       shape underneath it - the way dat_db_sql_modify_fallback stands a fresh
       CREATE over a procedure the server would not give. The shape is the ALTER
       the door promises, over the SELECT prompt the templates use, so the window
       is runnable once the body is filled in. */
    ng_str_puts(out, "-- The definition of this view could not be fetched (permissions, or the view is no longer there); the shape below is a fresh skeleton.\n");
    ng_str_puts(out, "ALTER VIEW ");
    dat_script_target(out, t, dialect);
    ng_str_puts(out, "\nAS\nSELECT " SQL_PH_COL " " SQL_PH_TYPE " FROM " SQL_PH_TABLE "\n");
}



#endif /* DAT_DB_IMPL_DONE */
#endif /* DAT_DB_IMPL */

#endif /* DAT_DB_H */
/*
SQLon - dat_sql.h
SQL language layer: one dialect-aware tokenizer feeds syntax colouring, code
folding, batch splitting and the intellisense context.

Dialects: NG_DIALECT_TSQL (SQL Server) / NG_DIALECT_SQLITE (default).
Single header, no allocation: everything works on fixed caller-provided arrays.
*/
#ifndef DAT_SQL_H
#define DAT_SQL_H

#include <string.h>
#include "ng_common.h"
#include "ng_config.h"
#include "dat_keywords.h"

/* ---- token kinds ------------------------------------------------------- */
typedef enum {
    T_SPACE = 0, T_COMMENT, T_STRING, T_NUMBER, T_WORD, T_QUOTED, T_VAR,
    T_OP, T_DOT, T_COMMA, T_SEMI, T_LPAREN, T_RPAREN, T_STAR, T_BAD, T_KINDS
} dat_tokkind;

typedef struct { int a, b; } dat_span;
typedef struct { int a, b; int kind; } dat_tok;

/* ---- word list membership (tables in dat_keywords.h, lexicographically sorted) */
/* declared here, defined under DAT_SQL_IMPL below */
int sqlw_has(const char* const* tab, int n, const char* w, int len);
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_is_kw   (const char* w, int len, int d);
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_is_type (const char* w, int len, int d);
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_is_func (const char* w, int len, int d);
/* ---- tokenizer --------------------------------------------------------- */
/* Tokenizes sql[from,to). Returns the number of tokens written (may saturate). */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_lex(const char* sql, size_t from, size_t to, int dialect, dat_tok* out, int maxOut);
/* ---- the batch separator ---------------------------------------------- */
/* A line that says "send what you have so far".

   No engine accepts the word GO: it is an instruction to the tool that reads the
   script, and this program is that tool, so the cut is made here and each batch is
   its own round trip (a CREATE PROCEDURE and its call cannot be one send - the
   procedure does not exist until the first send is answered).

   The rule, exactly: GO must have nothing but whitespace before it on its line,
   and after it only whitespace, at most one positive integer (how many times the
   ended batch is sent), and whitespace or comments to the end of the line. The
   scan is lexical, not line-based: a GO inside a string literal, a multi-line block
   comment or a quoted name is not a separator, and only the tokenizer can tell.
   Tokens are read in chunks and the scan resumes at a token boundary (the trick
   dat_sql_runs already uses): a string or comment is one token, so no chunk begins
   inside one. */
typedef struct {
    const char* sql; size_t len; int dialect;
    dat_tok t[NG_SQL_MAXTOK];
    size_t base;              /* where the next chunk is lexed from */
    int i, n;                 /* the tokens of this chunk, and how far I have read */
} dat_sql_scan;

/* A GO line's own count is refused rather than rounded: "GO 0"/"GO 50000" ask for
   something the program will not do, and sending once in silence would be agreeing to
   something it was never asked to. */
#define DAT_GO_MAX_SEND 1000

/* declared here, defined under DAT_SQL_IMPL below */
void dat_sql_scan_begin(dat_sql_scan* g, const char* sql, size_t len, int dialect);
/* Is this token this word, whichever way the person typed it? */
/* declared here, defined under DAT_SQL_IMPL below */
int sqltok_word_is(const char* sql, const dat_tok* t, const char* w);
/* One token at a time, refilling the chunk at the end of the last one. 0 means the text
   is read to the end. */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_scan_ready(dat_sql_scan* g);
/* Is this token the first thing on its line? Asked of the text rather than the token
   list, because "the previous token" may be in the previous chunk: a newline with only
   tabs/spaces before the word is the whole question. Two features ask it (the batch
   separator, the inferred terminator below); both want the same answer - is this word
   at the start of a line or inside somebody's sentence? */
/* declared here, defined under DAT_SQL_IMPL below */
int sql_first_on_line(const char* sql, int at);
/* Does the run of text contain a line break? (A whitespace token can hold several.) */
/* declared here, defined under DAT_SQL_IMPL below */
int sql_span_has_break(const char* sql, int a, int b);
/* The next separator in the text, or 0 when there is none left.

   *at    - offset the ended batch stops at (start of the GO line),
   *next  - offset the following batch starts at (past the GO line),
   *send  - how many times the ended batch is sent (>= 1),
   *bad   - a GO whose count will not be honoured: the caller says so out loud.

   A GO with something else after it on the line is not a separator - "GO SELECT 1"
   is text, and the engine says what it thinks of it. */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_scan_next(dat_sql_scan* g, size_t* at, size_t* next, int* send, int* bad);
/* The next boundary for the *sending* path, which is one rule wider than the GO
   rule above: a line whose first word is USE ends its batch there too, as if a
   GO followed - the USE runs as its own batch and the next line starts fresh.
   *at is the end of the USE line and *next the start of the line after it, so
   the USE belongs to the batch it ends, not the one after. A GO the person
   typed under a USE is still found: the empty piece between the two is not
   sent (dat_db_exec already refuses empty batches), so no empty send appears.
   Only the execution split asks this - the colouring (dat_sql_runs) keeps the
   plain GO scan, because a database name is not a control word. */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_scan_exec_next(dat_sql_scan* g, size_t* at, size_t* next, int* send, int* bad);
/* ---- the statement terminator the person did not type ------------------ */
/* `SELECT 1` on one line and `SELECT 2` on the next is two statements; today the engine
   says so, as a syntax error, because nothing ended the first. A console can finish the
   sentence: where a line begins with a word that can only *begin* a statement and what
   precedes is something a statement can *end* with, a ';' is inferred and inserted into
   what gets sent.

   The word lists carry the care, and every entry is chosen to infer too little:
   - A word that can both begin a statement and continue one is not a starter: SET and
     WITH are out (`UPDATE t` / `SET x=1`, `FROM orders` / `WITH (NOLOCK)` are one
     statement). BEGIN/IF/WHILE/ELSE are out - cutting `IF x=1` / `BEGIN` makes two
     wrong statements out of one right one.
   - The word *before* the break is asked too: a starter can follow a line break
     (`FROM t` / `UNION` / `SELECT b` is one query). Words a statement cannot end with
     - UNION, AND, FROM, comma, open bracket, an operator - make the break a continuation.
   - Two statements take a query as a part: `INSERT INTO t` / `SELECT 1` is one
     statement, and a statement led by WITH is a CTE whose body is the SELECT after its
     brackets; while such a body is owed a SELECT does not start a new statement. Both
     are let go once the body is read (the first unbracketed SELECT satisfies them,
     VALUES satisfies an INSERT - `INSERT ... (a) VALUES (1)` / `SELECT *` is two
     statements). Only a *leading* WITH counts as a CTE; a WITH after FROM is a hint.
   - A break inside brackets or inside a BEGIN ... END compound infers nothing: those
     are exactly where an inserted ';' would cut a correct statement - the one failure
     this feature is not allowed.
   - An IF/WHILE/ELSE owes a statement; while owed, no boundary is inferred
     (`IF EXISTS (...)` / `DROP TABLE t` / `SELECT 1` splits before the SELECT).

   Nothing is said about an inference - no message, no mark. A script that still does
   not parse gets the engine's error on the line it fell on; the tool has done the
   reading it is sure about.

   This reads a batch, not a script: separators are cut out first, so a GO line is
   never in front of it. */

/* Words that can only begin a statement. Sorted, because the lookup is the same binary
   search the keyword tables use. */
static const char* const sqlsLead[] = {
    "ALTER", "COMMIT", "CREATE", "DECLARE", "DELETE", "DROP", "EXEC", "EXECUTE", "GRANT",
    "INSERT", "MERGE", "REVOKE", "ROLLBACK", "SAVEPOINT", "SELECT", "TRUNCATE", "UPDATE",
    "USE"
};
/* Words a statement cannot end with, so a line break after one is a continuation. */
static const char* const sqlsDangling[] = {
    "ALL", "AND", "ANY", "AS", "BETWEEN", "BY", "CASE", "CROSS", "DISTINCT", "ELSE",
    "EXCEPT", "FROM", "FULL", "GROUP", "HAVING", "IN", "INNER", "INTERSECT", "INTO",
    "IS", "JOIN", "LEFT", "LIKE", "NOT", "OFFSET", "ON", "OR", "ORDER", "OUTER", "SELECT",
    "SET", "SOME", "TOP", "UNION", "VALUES", "WHEN", "WHERE", "WITH"
};
#define DAT_WORDS(a) (a), (int)(sizeof(a) / sizeof(char*))

/* Could a statement have ended at this token? */
/* declared here, defined under DAT_SQL_IMPL below */
int sql_tok_can_end(const char* sql, const dat_tok* t);
/* Copy `sql` into `out` with a ';' inserted at every inferred boundary, and return 1.
   With nothing to infer, return 0 and send what was given: an already-terminated script
   goes out byte for byte as typed. */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_infer_semi(const char* sql, size_t len, int dialect, ng_str* out);
/* ---- per-codepoint colour runs ---------------------------------------- */
/* Fills runs[] (one entry per codepoint) for the text sql[0,len).
   Returns the number of codepoints written. Truncates at maxRuns. */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_runs(const char* sql, size_t len, int dialect, int* runs, int maxRuns);
/* run kind of the codepoint at a byte offset (for the caret status readout) */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_run_at(const char* sql, size_t len, int dialect, size_t bytePos);
/* ---- folding: BEGIN ... END regions ----------------------------------- */
/* 1-based line numbers, both ends inclusive. Unbalanced BEGINs are not
   foldable. Nested regions are emitted inner-first (in the order they close). */
typedef struct { int start, end; } dat_foldrange;
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_folds(const char* sql, size_t len, int dialect, dat_foldrange* out, int maxOut);

/* ---- intellisense context --------------------------------------------- */
typedef enum { IQ_NONE = 0, IQ_TABLE, IQ_COLUMN, IQ_ALIAS, IQ_DATABASE, IQ_KEYWORD, IQ_PROC } dat_qkind;
#define DAT_ALIAS_MAX 8
typedef struct {
    dat_qkind kind;
    char word[NG_NAME_MAX];        /* partial word being typed          */
    char qualifier[NG_NAME_MAX];   /* text before a '.', e.g. an alias  */
    char table[NG_NAME_MAX];       /* nearest object in the statement   */
    int  inString;                   /* caret is inside a string literal  */
    /* "FROM Person AS p" means p.Title names a column of Person. Without this table an
       alias qualifier resolves to nothing and the popup after "p." is empty - the
       common case in a joined query. */
    char aliasName[DAT_ALIAS_MAX][NG_NAME_MAX];
    char aliasTo  [DAT_ALIAS_MAX][NG_NAME_MAX];
    int  nalias;
    /* Set by the caller when the qualifier names a schema of the catalog
       ("dbo."): completion then offers that schema's objects instead of the
       columns of a table. The language layer cannot know the catalog, so the
       app decides and this carries the decision. */
    int  qualSchema;
} dat_qctx;

/* the table an alias stands for, or the name itself when it is not one */
/* declared here, defined under DAT_SQL_IMPL below */
void dat_sql_resolve(const dat_qctx* c, const char* name, char* out, int outSz);
/* start of the statement containing pos: text after the previous ';' or standalone GO.
   Approximate on purpose - a ';' inside a string only widens the window, costing tokens
   but never losing an alias. */
/* declared here, defined under DAT_SQL_IMPL below */
size_t sqlscan_stmt_start(const char* sql, size_t pos);
/* token text with any "..." / [...] / `...` wrapper removed: the "Script Table as"
   generators emit bracketed names, so completion must see through the quoting. */
/* declared here, defined under DAT_SQL_IMPL below */
void sqltok_name(const char* sql, const dat_tok* t, char* out, int outSz);
/* declared here, defined under DAT_SQL_IMPL below */
int sqltok_is_kw_at(const char* sql, const dat_tok* t, const char* kw);
/* declared here, defined under DAT_SQL_IMPL below */
void dat_sql_query_context(const char* sql, size_t len, size_t pos, int dialect, dat_qctx* c);
/* ---- completion candidates -------------------------------------------- */
/* A catalog flattened to what completion needs. The application builds this
   array out of the object tree it already holds; keeping the matching and the
   ordering here means they can be tested without a UI, a database or a GPU. */
typedef enum {
    SC_KEYWORD = 0, SC_TYPE, SC_FUNCTION, SC_TABLE, SC_VIEW, SC_COLUMN, SC_PROCEDURE, SC_OBJECT,
    /* a curated "likely next" keyword - FROM after a finished select expression,
       the joins after a table reference. Same shape as SC_KEYWORD (no icon, no
       owner), ranked below every schema candidate, so the popup can tell the two
       apart and tests can name them. */
    SC_NEXTKW
} dat_candkind;
/* detail is the faint note the popup shows beside the name - the type of a
   column ("int, nullable"), "()" for a function - and schema is the owning
   schema, so a schema-qualified list ("dbo.") can be cut to one schema. */
typedef struct { const char* name; const char* owner; int kind; const char* detail; const char* schema; } dat_objref;
/* owner is where a column came from: the ranking reads it, the popup does
   not. detail is what the popup shows. */
typedef struct { char name[NG_NAME_MAX]; char owner[NG_NAME_MAX]; char detail[NG_NAME_MAX]; int kind; int exact; int rank; } dat_cand;

#define DAT_CAND_POOL 160

/* declared here, defined under DAT_SQL_IMPL below */
int sqlci_prefix(const char* name, const char* pre);
/* declared here, defined under DAT_SQL_IMPL below */
void sqlcand_add(dat_cand* pool, int* n, const char* name, const char* owner, const char* detail, int kind, const char* word);
/* kind then name, both case-insensitive: the same order the object explorer
   uses, so a list of columns reads the same in the popup as in the tree. */
/* Does this statement already name that table? "SELECT Bu ... FROM Person AS p"
   names Person, so its BusinessEntityID outranks one from a table the sentence
   never mentions. */
/* declared here, defined under DAT_SQL_IMPL below */
int sqlstmt_names_table(const dat_qctx* c, const char* owner);
/* declared here, defined under DAT_SQL_IMPL below */
int sqlcand_before(const dat_cand* a, const dat_cand* b);
/* The words a sentence most likely wants NEXT: after a finished select
   expression, or after a table reference the sentence has already made, the
   person reaches for FROM, WHERE, the joins, GROUP BY ... - not for the whole
   keyword table. Curated, dialect-aware, a dozen or so entries per dialect;
   dat_sql_complete offers them below the schema candidates and prefix-filters
   them by the caret word like every other candidate. */
/* declared here, defined under DAT_SQL_IMPL below */
const char* const* dat_sql_next_keywords(int* n, int dialect);
/* Returns the number of matches found, which may exceed what was copied into out:
   a truncated list must be reported as truncated, or a user cannot tell "no more
   exist" from "the list is capped". */
/* declared here, defined under DAT_SQL_IMPL below */
int dat_sql_complete(const dat_qctx* c, const dat_objref* objs, int nobjs, int dialect, dat_cand* out, int max);
/* colour for a run kind (theme constants live in ng_config.h) */
/* declared here, defined under DAT_SQL_IMPL below */
ng_color dat_run_color(int run);

/* ---- impl ----
   Exactly one TU per binary defines DAT_SQL_IMPL before including this header
   (see libs/data/README.md); elsewhere these are prototypes only and libdata.a
   answers the calls. */
#ifdef DAT_SQL_IMPL
#ifndef DAT_SQL_IMPL_DONE
#define DAT_SQL_IMPL_DONE

int sqlw_has(const char* const* tab, int n, const char* w, int len) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const char* s2 = tab[mid];
        int sl = (int)strlen(s2);
        int cmp = 0;
        int k;
        for (k = 0; k < ng_min(len, sl); k++) {
            char ca = w[k], cb = s2[k];
            if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
            if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
            if (ca != cb) { cmp = (ca < cb) ? -1 : 1; break; }
        }
        if (!cmp && len != sl) cmp = (len < sl) ? -1 : 1;
        if (!cmp) return 1;
        if (cmp < 0) hi = mid - 1; else lo = mid + 1;
    }
    return 0;
}


int dat_sql_is_kw   (const char* w, int len, int d) { return d == NG_DIALECT_TSQL ? sqlw_has(dat_kw_tsql,  (int)(sizeof(dat_kw_tsql)/sizeof(char*)),  w, len) : sqlw_has(dat_kw_sqlite, (int)(sizeof(dat_kw_sqlite)/sizeof(char*)), w, len); }


int dat_sql_is_type (const char* w, int len, int d) { return d == NG_DIALECT_TSQL ? sqlw_has(dat_typ_tsql,  (int)(sizeof(dat_typ_tsql)/sizeof(char*)),  w, len) : sqlw_has(dat_typ_sqlite, (int)(sizeof(dat_typ_sqlite)/sizeof(char*)), w, len); }


int dat_sql_is_func (const char* w, int len, int d) { return d == NG_DIALECT_TSQL ? sqlw_has(dat_fn_tsql,  (int)(sizeof(dat_fn_tsql)/sizeof(char*)),  w, len) : sqlw_has(dat_fn_sqlite, (int)(sizeof(dat_fn_sqlite)/sizeof(char*)), w, len); }


int dat_sql_lex(const char* sql, size_t from, size_t to, int dialect, dat_tok* out, int maxOut) {
    size_t i = from;
    int n = 0;
    while (i < to && n < maxOut) {
        char c = sql[i];
        dat_tok t; t.a = (int)i; t.kind = T_SPACE;
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            while (i < to && (sql[i] == '\n' || sql[i] == '\r' || sql[i] == '\t' || sql[i] == ' ')) i++;
            t.b = (int)i;
        } else if (c == '-' && i + 1 < to && sql[i+1] == '-') {
            t.kind = T_COMMENT;
            while (i < to && sql[i] != '\n') i++;
            t.b = (int)i;
        } else if (c == '/' && i + 1 < to && sql[i+1] == '*') {
            t.kind = T_COMMENT;
            i += 2;
            int closed = 0;
            while (i + 1 < to) {
                if (sql[i] == '*' && sql[i+1] == '/') { closed = 1; break; }
                i++;
            }
            /* the terminator belongs to the token: testing "did we reach the end of
               the text" instead called every script ending on a comment unterminated
               and painted it as an error. */
            i = closed ? i + 2 : to;
            t.b = (int)i;
            if (!closed) t.kind = T_BAD;              /* unterminated block comment */
        /* Strings: the bare quote, the x'' blob literal, and - in T-SQL only -
           the N'' Unicode literal. SQLite has no N'' literal, so there n'foo'
           is the word n followed by the string 'foo': the reading the engine
           gives it, and the one colouring and statement splitting must follow. */
        } else if (c == '\'' || ((c == 'x' || c == 'X') && i + 1 < to && sql[i+1] == '\'') ||
                   (dialect == NG_DIALECT_TSQL && (c == 'N' || c == 'n') && i + 1 < to && sql[i+1] == '\'')) {
            t.kind = T_STRING;
            if (sql[i] != '\'') i++;                   /* prefix character */
            i++;                                       /* opening quote */
            int closed = 0;
            while (i < to) {
                if (sql[i] == '\'') {
                    if (i + 1 < to && sql[i+1] == '\'') { i += 2; continue; }   /* '' inside */
                    i++; closed = 1; break;
                }
                i++;
            }
            t.b = (int)i;
            if (!closed) t.kind = T_BAD;              /* unterminated string */
        } else if (c == '"' || c == '`' || c == '[') {
            char close = (c == '[') ? ']' : c;
            t.kind = T_QUOTED;
            i++;
            while (i < to && sql[i] != close) i++;
            if (i < to) i++; else t.kind = T_BAD;
            t.b = (int)i;
        } else if (ng_is_digit(c)) {
            t.kind = T_NUMBER;
            if (c == '0' && i + 1 < to && (sql[i+1] == 'x' || sql[i+1] == 'X')) {
                i += 2;
                while (i < to && (ng_is_digit(sql[i]) || (sql[i] >= 'a' && sql[i] <= 'f') || (sql[i] >= 'A' && sql[i] <= 'F'))) i++;
            } else {
                int dot = 0, exp = 0;
                while (i < to) {
                    char d = sql[i];
                    if (ng_is_digit(d)) { i++; continue; }
                    if (d == '.' && !dot && !exp) { dot = 1; i++; continue; }
                    if ((d == 'e' || d == 'E') && !exp) {
                        size_t j = i + 1;
                        if (j < to && (sql[j] == '+' || sql[j] == '-')) j++;
                        if (j < to && ng_is_digit(sql[j])) { exp = 1; i = j; continue; }
                    }
                    break;
                }
            }
            t.b = (int)i;
        } else if (ng_is_ident_char(c)) {
            t.kind = T_WORD;
            while (i < to && ng_is_ident_char(sql[i])) i++;
            t.b = (int)i;
        } else if (c == '@' || (dialect == NG_DIALECT_TSQL && (c == '#' || c == ':')) ||
                   (dialect != NG_DIALECT_TSQL && (c == ':' || c == '?' || c == '$'))) {
            t.kind = T_VAR;
            i++;
            if (i < to && sql[i] == '@') i++;
            while (i < to && ng_is_ident_char(sql[i])) i++;
            t.b = (int)i;
        } else if (c == '.') { t.kind = T_DOT; i++; t.b = (int)i; }
        else if (c == ',')   { t.kind = T_COMMA; i++; t.b = (int)i; }
        else if (c == ';')   { t.kind = T_SEMI; i++; t.b = (int)i; }
        else if (c == '(')   { t.kind = T_LPAREN; i++; t.b = (int)i; }
        else if (c == ')')   { t.kind = T_RPAREN; i++; t.b = (int)i; }
        else if (c == '*')   { t.kind = T_STAR; i++; t.b = (int)i; }
        else { t.kind = T_OP; i++; t.b = (int)i; }
        out[n++] = t;
    }
    return n;
}


void dat_sql_scan_begin(dat_sql_scan* g, const char* sql, size_t len, int dialect) {
    g->sql = sql; g->len = len; g->dialect = dialect;
    g->base = 0; g->i = 0; g->n = 0;
}


int sqltok_word_is(const char* sql, const dat_tok* t, const char* w) {
    int n = t->b - t->a, k = 0;
    while (w[k] && k < n) {
        char ca = sql[t->a + k], cb = w[k];
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
        if (ca != cb) return 0;
        k++;
    }
    return k == n && !w[k];
}


int dat_sql_scan_ready(dat_sql_scan* g) {
    while (g->i >= g->n) {
        if (g->base >= g->len) return 0;
        g->n = dat_sql_lex(g->sql, g->base, g->len, g->dialect, g->t, NG_SQL_MAXTOK);
        g->i = 0;
        if (g->n <= 0) { g->base = g->len; return 0; }
        if ((size_t)g->t[g->n - 1].b <= g->base) { g->base = g->len; return 0; }  /* no progress: stop rather than spin */
        g->base = (size_t)g->t[g->n - 1].b;
    }
    return 1;
}


int sql_first_on_line(const char* sql, int at) {
    if (at <= 0) return 1;
    for (int j = at - 1; j >= 0; j--) {
        char c = sql[j];
        if (c == '\n') return 1;
        if (c != ' ' && c != '\t' && c != '\r') return 0;
    }
    return 1;
}


int sql_span_has_break(const char* sql, int a, int b) {
    for (int j = a; j < b; j++) if (sql[j] == '\n') return 1;
    return 0;
}


/* Read the GO token g->i points at - its count, its comments, and whether the
   line is a separator at all. 1 means a separator was found and the outputs are
   set; 0 means the line turned out to be text ("GO SELECT 1") and g->i is left
   past what was read, for the caller to keep scanning from. */
static int dat_sql_scan_go_line(dat_sql_scan* g, size_t* at, size_t* next, int* send, int* bad) {
    const dat_tok* t = &g->t[g->i];
    g->i++;
    size_t ls = (size_t)t->a, end = (size_t)t->b;
        for (size_t j = ls; j > 0; j--) if (g->sql[j - 1] == '\n') { ls = j; break; }
        int count = 1, sawBad = 0, isSep = 1;
        /* the rest of the line, token by token */
        for (;;) {
            if (!dat_sql_scan_ready(g)) break;              /* the text ends here */
            const dat_tok* u = &g->t[g->i];
            if (u->kind == T_SPACE) {
                if (sql_span_has_break(g->sql, u->a, u->b)) { end = (size_t)u->b; break; }
                end = (size_t)u->b; g->i++; continue;
            }
            if (u->kind == T_COMMENT) { end = (size_t)u->b; g->i++; continue; }
            if (u->kind == T_NUMBER) {
                if (count != 1) { sawBad = 1; g->i++; continue; }   /* GO 2 3: two counts */
                long v = 0;
                int ok = 1;
                for (int k = u->a; k < u->b; k++) {
                    if (g->sql[k] < '0' || g->sql[k] > '9') { ok = 0; break; }
                    v = v * 10 + (g->sql[k] - '0');
                    if (v > DAT_GO_MAX_SEND) { ok = 0; break; }
                }
                if (!ok || v < 1) { sawBad = 1; count = 1; }   /* refused: once, and said so */
                else count = (int)v;
                end = (size_t)u->b; g->i++; continue;
            }
            /* Something that is not a count, a comment or whitespace. The only question
               is whether the line reached its end first. */
            if (sql_span_has_break(g->sql, (int)end, u->a)) break;
            isSep = 0;
            break;
        }
        if (!isSep) return 0;      /* the line was GO followed by something: text */
        *at = ls; *next = end; *send = count; *bad = sawBad;
        return 1;
}


int dat_sql_scan_next(dat_sql_scan* g, size_t* at, size_t* next, int* send, int* bad) {
    *bad = 0; *send = 1;
    while (dat_sql_scan_ready(g)) {
        const dat_tok* t = &g->t[g->i];
        if (t->kind != T_WORD || !sqltok_word_is(g->sql, t, "GO") ||
            !sql_first_on_line(g->sql, t->a)) { g->i++; continue; }
        if (dat_sql_scan_go_line(g, at, next, send, bad)) return 1;
    }
    return 0;
}


int dat_sql_scan_exec_next(dat_sql_scan* g, size_t* at, size_t* next, int* send, int* bad) {
    *bad = 0; *send = 1;
    while (dat_sql_scan_ready(g)) {
        const dat_tok* t = &g->t[g->i];
        if (t->kind == T_WORD && sql_first_on_line(g->sql, t->a)) {
            if (sqltok_word_is(g->sql, t, "USE")) {
                /* The batch ends at the end of this line: the USE is the last thing
                   in it, and the line after starts the next batch. g->i moves past
                   every token that begins on this line so the next call cannot
                   find the same USE again and the loop cannot spin. */
                size_t e = (size_t)t->b;
                while (e < g->len && g->sql[e] != '\n') e++;
                g->i++;
                while (dat_sql_scan_ready(g) && (size_t)g->t[g->i].a < e) g->i++;
                *at = e; *next = (e < g->len) ? e + 1 : e;
                *send = 1;
                return 1;
            }
            if (sqltok_word_is(g->sql, t, "GO")) {
                if (dat_sql_scan_go_line(g, at, next, send, bad)) return 1;
                continue;          /* GO followed by text: text, keep scanning */
            }
        }
        g->i++;
    }
    return 0;
}


int sql_tok_can_end(const char* sql, const dat_tok* t) {
    switch (t->kind) {
        case T_WORD:    return !sqlw_has(DAT_WORDS(sqlsDangling), sql + t->a, t->b - t->a);
        case T_QUOTED: case T_NUMBER: case T_STRING: case T_VAR: case T_RPAREN:
            return 1;
        default:
            return 0;           /* operators, comma, dot, open bracket, semicolon, comment */
    }
}


int dat_sql_infer_semi(const char* sql, size_t len, int dialect, ng_str* out) {
    dat_sql_scan g;
    dat_sql_scan_begin(&g, sql, len, dialect);
    ng_str_clear(out);

    dat_tok prev;
    int havePrev = 0;
    int brackets = 0;           /* ( ) depth: a break inside them continues a statement */
    int block = 0;              /* BEGIN ... END compounds open here */
    int beginPending = 0;       /* BEGIN seen, its kind not decided yet */
    int owed = 0;               /* an IF/WHILE/ELSE is still owed its statement */
    int insertBody = 0, withBody = 0;    /* this statement owes a query, and so takes a SELECT */
    int seen = 0;               /* significant tokens of the statement being read */
    size_t copyFrom = 0;
    int did = 0;

    while (dat_sql_scan_ready(&g)) {
        const dat_tok* t = &g.t[g.i++];

        if (t->kind == T_LPAREN) brackets++;
        else if (t->kind == T_RPAREN && brackets > 0) brackets--;

        if (t->kind == T_WORD) {
            if (beginPending) {
                /* BEGIN TRAN and BEGIN TRANSACTION are a transaction, not a compound;
                   dat_sql_folds makes the same distinction for the same reason. */
                if (!sqltok_word_is(sql, t, "TRAN") && !sqltok_word_is(sql, t, "TRANSACTION"))
                    block++;
                beginPending = 0;
            }
            if (sqltok_word_is(sql, t, "END")) {
                if (block > 0) { block--; if (block == 0) owed = 0; }   /* the block is the body */
            } else if (sqltok_word_is(sql, t, "BEGIN")) {
                beginPending = 1;
            }
        }

        int isLead = (t->kind == T_WORD &&
                      sqlw_has(DAT_WORDS(sqlsLead), sql + t->a, t->b - t->a));

        /* The boundary itself. Every part of this condition is a case where inferring
           would cut a statement that was whole, kept out. */
        if (isLead && havePrev && brackets == 0 && block == 0 && !owed &&
            sql_first_on_line(sql, t->a) && sql_tok_can_end(sql, &prev) &&
            !((insertBody || withBody) && sqltok_word_is(sql, t, "SELECT"))) {
            ng_str_add(out, sql + copyFrom, (size_t)prev.b - copyFrom);
            ng_str_putc(out, ';');
            copyFrom = (size_t)prev.b;
            did = 1;
            insertBody = 0; withBody = 0; owed = 0; seen = 0;
        } else if (isLead && owed) {
            /* This word is the statement the control word was owed: it may not be split
               off, and after it nothing is owed. */
            owed = 0;
        }

        if (t->kind == T_WORD) {
            /* The body has been read: everything the statement owed a query for is over. */
            if (brackets == 0 && sqltok_word_is(sql, t, "SELECT")) insertBody = 0;
            if (brackets == 0 && sqltok_word_is(sql, t, "SELECT")) withBody = 0;
            if (sqltok_word_is(sql, t, "VALUES")) insertBody = 0;
            if (brackets == 0 && block == 0 &&
                (sqltok_word_is(sql, t, "IF") || sqltok_word_is(sql, t, "WHILE") ||
                 sqltok_word_is(sql, t, "ELSE")))
                owed = 1;
        }

        if (t->kind != T_SPACE && t->kind != T_COMMENT) {
            if (!seen) {
                /* The word a statement leads with is what decides whether it owes a query.
                   Only the WITH that leads is a CTE; a WITH after FROM is a table hint. */
                if (sqltok_word_is(sql, t, "WITH")) withBody = 1;
                else if (sqltok_word_is(sql, t, "INSERT")) insertBody = 1;
            }
            seen++;
            prev = *t; havePrev = 1;
        }

        /* A semicolon the person typed ends the statement being read: what it owed - a
           query for a body, a statement to an IF - it owes no longer. This comes after
           the token is counted, because a ';' ends the statement before it: counted the
           other way round, the INSERT in `... ;\nINSERT INTO t\nSELECT 1` never gets the
           body it is owed. */
        if (t->kind == T_SEMI) { insertBody = 0; withBody = 0; owed = 0; seen = 0; }
    }

    if (did) ng_str_add(out, sql + copyFrom, len - copyFrom);
    return did;
}


int dat_sql_runs(const char* sql, size_t len, int dialect, int* runs, int maxRuns) {
    /* The token buffer is fixed; the script is not: resume at the end of the
       last token. A resumed chunk starts on a token boundary and a comment or
       string is one token, so no chunk begins inside one. */
    /* The word that cuts a batch is painted as the control it is. The span comes from
       the scan the executor splits with, not a second rule about the same word: one
       question - `GO SELECT 1` is text to the executor and must be text on screen, and
       only the scan knows that. */
    static dat_sql_scan g;              /* 6 KB of token window: this is cached per edit */
    size_t goAt = 0, goNext = 0;
    int goMore = 0, goSend = 1, goBad = 0;
    dat_sql_scan_begin(&g, sql, len, dialect);
    goMore = dat_sql_scan_next(&g, &goAt, &goNext, &goSend, &goBad);

    dat_tok t[NG_SQL_MAXTOK];
    int r = 0, prevKind = -1;
    size_t from = 0;
    while (from < len && r < maxRuns) {
        int n = dat_sql_lex(sql, from, len, dialect, t, NG_SQL_MAXTOK);
        if (n <= 0) break;
        for (int k = 0; k < n && r < maxRuns; k++) {
        int kind;
        switch (t[k].kind) {
            case T_COMMENT: kind = RUN_COMMENT; break;
            case T_STRING:  kind = RUN_STRING;  break;
            case T_BAD:     kind = RUN_BAD;     break;
            case T_NUMBER:  kind = RUN_NUMBER;  break;
            case T_VAR:     kind = RUN_VAR;     break;
            case T_QUOTED:  kind = RUN_OBJECT;  break;
            case T_DOT: case T_COMMA: case T_SEMI: case T_LPAREN: case T_RPAREN:
            case T_OP: case T_STAR: kind = RUN_OP; break;
            case T_WORD: {
                const char* w = sql + t[k].a;
                int wl = t[k].b - t[k].a;
                /* function call? */
                size_t j = (size_t)t[k].b;
                while (j < len && (sql[j] == ' ' || sql[j] == '\t')) j++;
                int call = (j < len && sql[j] == '(');
                if (k > 0 ? t[k-1].kind == T_DOT : prevKind == T_DOT) kind = RUN_OBJECT;
                else if (dat_sql_is_kw(w, wl, dialect)) kind = RUN_KEYWORD;
                else if (dat_sql_is_type(w, wl, dialect)) kind = RUN_TYPE;
                else if (call) kind = dat_sql_is_func(w, wl, dialect) ? RUN_FUNCTION : RUN_PLAIN;
                else kind = RUN_PLAIN;
                break;
            }
            default: kind = RUN_PLAIN; break;
        }
        /* one run entry per codepoint inside this token */
        size_t i = (size_t)t[k].a;
        while (i < (size_t)t[k].b && r < maxRuns) {
            while (goMore && i >= goNext)
                goMore = dat_sql_scan_next(&g, &goAt, &goNext, &goSend, &goBad);
            if (goMore && i >= goAt) kind = RUN_KEYWORD;
            runs[r++] = kind;
            i += (size_t)ng_u8_len((unsigned char)sql[i]);
        }
        }
        if ((size_t)t[n-1].b <= from) break;      /* no progress: stop rather than spin */
        from = (size_t)t[n-1].b;
        prevKind = t[n-1].kind;
    }
    return r;
}


int dat_sql_run_at(const char* sql, size_t len, int dialect, size_t bytePos) {
    static int runs[NG_TEXT_MAX_RUNS];
    dat_sql_runs(sql, len, dialect, runs, NG_TEXT_MAX_RUNS);
    size_t i = 0; int r = 0;
    while (i < len && r < NG_TEXT_MAX_RUNS) {
        size_t step = (size_t)ng_u8_len((unsigned char)sql[i]);
        if (i + step > bytePos) return runs[r];
        i += step; r++;
    }
    return RUN_PLAIN;
}


int dat_sql_folds(const char* sql, size_t len, int dialect, dat_foldrange* out, int maxOut) {
    /* The token buffer is fixed; the script is not: a single pass of
       NG_SQL_MAXTOK tokens does not cover a long script, so folding resumes
       at the end of the last token - the trick dat_sql_runs already uses: a
       resumed chunk starts on a token boundary, and a comment or string is one
       token, so no chunk begins inside one.

       The one thing a fold needs from the token after a BEGIN - is it the TRAN
       of a BEGIN TRAN? - is held open across the seam: a BEGIN waits for the
       next token that is not whitespace, wherever it is, and a BEGIN the text
       never answers is a block, as the single pass read it. */
    dat_tok t[NG_SQL_MAXTOK];
    int pending[NG_MAX_FOLDS], nPend = 0, nFold = 0, line = 1;
    int beginLine = 0, awaiting = 0;      /* a BEGIN waiting for the token that decides it */
    size_t from = 0;
    while (from < len) {
        int n = dat_sql_lex(sql, from, len, dialect, t, NG_SQL_MAXTOK);
        if (n <= 0) break;
        for (int k = 0; k < n; k++) {
            /* advance the line counter over every newline we skipped */
            for (int c = t[k].a; c < t[k].b; c++) if (sql[c] == '\n') line++;
            /* the token that decides a waiting BEGIN: the first one that is not
               whitespace - the same token the old lookahead saw, whether it came
               from this chunk or the next one */
            if (awaiting && t[k].kind != T_SPACE) {
                awaiting = 0;
                int isTran = 0;
                if (t[k].kind == T_WORD) {
                    int l2 = t[k].b - t[k].a;
                    if ((l2 == 4 && ng_ci_eq(sql + t[k].a, "TRAN", 4)) ||
                        (l2 == 11 && ng_ci_eq(sql + t[k].a, "TRANSACTION", 11))) isTran = 1;
                }
                /* BEGIN TRAN/TRANSACTION is a transaction, not a block */
                if (!isTran && nPend < NG_MAX_FOLDS) pending[nPend++] = beginLine;
            }
            if (t[k].kind == T_COMMENT || t[k].kind == T_STRING) continue;
            if (t[k].kind != T_WORD) continue;
            int wl = t[k].b - t[k].a;
            const char* w = sql + t[k].a;
            if (wl == 3 && ng_ci_eq(w, "END", 3)) {
                if (nPend > 0) {
                    if (nFold < maxOut) { out[nFold].start = pending[--nPend]; out[nFold].end = line; nFold++; }
                }
            } else if (wl == 5 && ng_ci_eq(w, "BEGIN", 5)) {
                beginLine = line; awaiting = 1;
            }
        }
        if ((size_t)t[n-1].b <= from) break;      /* no progress: stop rather than spin */
        from = (size_t)t[n-1].b;
    }
    /* a BEGIN the text never answers is a block, as before */
    if (awaiting && nPend < NG_MAX_FOLDS) pending[nPend++] = beginLine;
    return nFold;
}


void dat_sql_resolve(const dat_qctx* c, const char* name, char* out, int outSz) {
    for (int i = 0; i < c->nalias; i++)
        if (ng_ci_eq(c->aliasName[i], name, (int)strlen(name)) && (int)strlen(c->aliasName[i]) == (int)strlen(name)) {
            snprintf(out, (size_t)outSz, "%s", c->aliasTo[i]);
            return;
        }
    snprintf(out, (size_t)outSz, "%s", name);
}


size_t sqlscan_stmt_start(const char* sql, size_t pos) {
    for (size_t i = pos; i-- > 0; ) {
        if (sql[i] == ';') return i + 1;
        if (sql[i] == '\n' && i + 2 < pos &&
            (sql[i+1] == 'G' || sql[i+1] == 'g') && (sql[i+2] == 'O' || sql[i+2] == 'o') &&
            (i + 3 >= pos || sql[i+3] == ' ' || sql[i+3] == '\r' || sql[i+3] == '\n' || sql[i+3] == ';'))
            return i + 3;
    }
    return 0;
}


void sqltok_name(const char* sql, const dat_tok* t, char* out, int outSz) {
    int a = t->a, b = t->b;
    if (b - a >= 2) {
        char c0 = sql[a], c1 = sql[b - 1];
        if ((c0 == '"' && c1 == '"') || (c0 == '[' && c1 == ']') ||
            (c0 == '`' && c1 == '`')) { a++; b--; }
    }
    int l = ng_min(b - a, outSz - 1);
    if (l < 0) l = 0;
    memcpy(out, sql + a, (size_t)l);
    out[l] = 0;
}


int sqltok_is_kw_at(const char* sql, const dat_tok* t, const char* kw) {
    int l = t->b - t->a;
    return t->kind == T_WORD && l == (int)strlen(kw) && ng_ci_eq(sql + t->a, kw, l);
}


void dat_sql_query_context(const char* sql, size_t len, size_t pos, int dialect, dat_qctx* c) {
    memset(c, 0, sizeof(*c));
    c->kind = IQ_NONE;
    pos = ng_min(pos, len);

    /* The backward pass reads the text in chunks - the trick
       dat_sql_runs already uses - rather than lexing [0, pos) into one fixed
       buffer, which a script with more than NG_SQL_MAXTOK tokens before the
       caret would overflow. Two small pieces of state carry what the
       pass needs: the last few raw tokens (the caret word and its qualifier
       sit within a token or two of the caret, and a whitespace run is one
       token), and the walk-back itself folded: the nearest break token (a ';'
       or a statement keyword) says what is expected, and the nearest plain
       name after that break is the statement's object. The fold answers a
       chunk at a time exactly what the backward walk over the whole token list
       answered, for a script of any length. */
#define DAT_QT_TAIL 16
    dat_tok tail[DAT_QT_TAIL];
    int ntail = 0;
    int brk = -1;                  /* the nearest break token: 0 for ';', else the IQ_* it stands for */
    size_t brkEnd = 0;             /* where that token ends */
    dat_tok plain = { 0, 0, T_SPACE };   /* the nearest plain (non-keyword) name */
    int havePlain = 0;
    dat_tok t[NG_SQL_MAXTOK];
    for (size_t from = 0; from < pos; ) {
        int n = dat_sql_lex(sql, from, pos, dialect, t, NG_SQL_MAXTOK);
        if (n <= 0) break;
        for (int j = 0; j < n; j++) {
            const dat_tok* tk = &t[j];
            if (tk->kind == T_SEMI) { brk = 0; brkEnd = (size_t)tk->b; }
            else if (tk->kind == T_WORD || tk->kind == T_QUOTED) {
                int cls = -1;
                if (sqltok_is_kw_at(sql, tk, "FROM") || sqltok_is_kw_at(sql, tk, "JOIN") ||
                    sqltok_is_kw_at(sql, tk, "UPDATE") || sqltok_is_kw_at(sql, tk, "INTO")) cls = IQ_TABLE;
                else if (dialect == NG_DIALECT_TSQL &&
                         (sqltok_is_kw_at(sql, tk, "EXEC") || sqltok_is_kw_at(sql, tk, "EXECUTE"))) cls = IQ_PROC;
                else if (sqltok_is_kw_at(sql, tk, "USE")) cls = IQ_DATABASE;
                else if (sqltok_is_kw_at(sql, tk, "SELECT") || sqltok_is_kw_at(sql, tk, "WHERE") ||
                         sqltok_is_kw_at(sql, tk, "ON") || sqltok_is_kw_at(sql, tk, "GROUP") ||
                         sqltok_is_kw_at(sql, tk, "ORDER") || sqltok_is_kw_at(sql, tk, "HAVING") ||
                         sqltok_is_kw_at(sql, tk, "SET") || sqltok_is_kw_at(sql, tk, "BY") ||
                         sqltok_is_kw_at(sql, tk, "AND") || sqltok_is_kw_at(sql, tk, "OR")) cls = IQ_COLUMN;
                if (cls >= 0) { brk = cls; brkEnd = (size_t)tk->b; }
                else if (!dat_sql_is_kw(sql + tk->a, tk->b - tk->a, dialect)) { plain = *tk; havePlain = 1; }
            }
        }
        /* keep the last few tokens: the caret analysis below reads them as the
           end of the token list */
        if (n >= DAT_QT_TAIL) {
            memcpy(tail, t + (n - DAT_QT_TAIL), sizeof(dat_tok) * DAT_QT_TAIL);
            ntail = DAT_QT_TAIL;
        } else {
            int keep = DAT_QT_TAIL - n;
            int take = ntail < keep ? ntail : keep;
            memmove(tail, tail + (ntail - take), sizeof(dat_tok) * (size_t)take);
            ntail = take;
            memcpy(tail + ntail, t, sizeof(dat_tok) * (size_t)n);
            ntail += n;
        }
        if ((size_t)t[n-1].b <= from) break;      /* no progress: stop rather than spin */
        from = (size_t)t[n-1].b;
    }

    /* caret word + qualifier */
    int k = ntail - 1;
    while (k >= 0 && tail[k].kind == T_SPACE) k--;
    if (k < 0) { c->kind = IQ_KEYWORD; return; }
    if (tail[k].kind == T_STRING) { c->inString = 1; return; }
    if (tail[k].kind == T_BAD && sql[tail[k].a] && (sql[tail[k].a] == '\'' || sql[tail[k].a] == '"' ||
        sql[tail[k].a] == '`' || sql[tail[k].a] == '[' || sql[tail[k].a] == 'N' || sql[tail[k].a] == 'n' ||
        sql[tail[k].a] == 'x' || sql[tail[k].a] == 'X')) { c->inString = 1; return; }

    /* Is the caret touching the end of that token? With lexing stopped at the
       caret, trailing spaces sit between it and the last word: "SELECT " has a
       WORD before the caret but the user is not completing "SELECT", they have
       finished it. Filtering the list by the previous word would then offer
       nothing at all. */
    int attached = (tail[k].b == (int)pos);
    int dotIdx = -1, wordIdx = -1;
    if (tail[k].kind == T_DOT) dotIdx = k;                       /* caret right after a dot  */
    else if ((tail[k].kind == T_WORD || tail[k].kind == T_VAR) && attached) {
        wordIdx = k;
        if (k > 0 && tail[k-1].kind == T_DOT) dotIdx = k - 1;    /* word follows a dot       */
    }
    if (wordIdx >= 0) {
        int l = ng_min(tail[wordIdx].b - tail[wordIdx].a, (int)sizeof(c->word) - 1);
        memcpy(c->word, sql + tail[wordIdx].a, (size_t)l); c->word[l] = 0;
    }
    if (dotIdx >= 0) {
        int j = dotIdx - 1;
        while (j >= 0 && tail[j].kind == T_SPACE) j--;
        if (j >= 0 && (tail[j].kind == T_WORD || tail[j].kind == T_QUOTED)) {
            int l = ng_min(tail[j].b - tail[j].a, (int)sizeof(c->qualifier) - 1);
            memcpy(c->qualifier, sql + tail[j].a, (size_t)l); c->qualifier[l] = 0;
        }
        c->kind = IQ_COLUMN;
    }

    /* aliases, forward: an alias sits after the name it renames and the rest of this
       function reads backwards, so it needs its own pass over the whole statement -
       people type the SELECT list first and the FROM after, and p.Title still has to
       know p is Person. Starting at the previous statement boundary keeps a long script
       from pushing the token cap into the working set.

       This pass reads in chunks too, and a match looks ahead over the tokens that
       follow it (name, . part, AS, alias - a dozen at most, a whitespace run being
       one token), so the look-ahead may straddle a chunk seam: the last tokens of
       a chunk are kept at the front of the buffer and re-read with the next one.
       Re-reading cannot record an alias twice - a match already recorded is refused
       by the duplicate check below, and one the seam cut short is completed now. */
#define DAT_QT_CARRY 16
    size_t from = sqlscan_stmt_start(sql, pos);
    dat_tok tf[NG_SQL_MAXTOK];
    int ncarry = 0;
    while (from < len) {
        int n = dat_sql_lex(sql, from, len, dialect, tf + ncarry, NG_SQL_MAXTOK - ncarry);
        if (n <= 0) break;
        int nf = ncarry + n;
        for (int j = 0; j < nf && c->nalias < DAT_ALIAS_MAX; j++) {
            if (!sqltok_is_kw_at(sql, &tf[j], "FROM") && !sqltok_is_kw_at(sql, &tf[j], "JOIN") &&
                !sqltok_is_kw_at(sql, &tf[j], "UPDATE")) continue;
            int p = j + 1;
            while (p < nf && tf[p].kind == T_SPACE) p++;
            if (p >= nf || (tf[p].kind != T_WORD && tf[p].kind != T_QUOTED)) continue;
            if (tf[p].kind == T_WORD && dat_sql_is_kw(sql + tf[p].a, tf[p].b - tf[p].a, dialect)) continue;
            char tbl[NG_NAME_MAX], al[NG_NAME_MAX];
            sqltok_name(sql, &tf[p], tbl, (int)sizeof tbl);
            al[0] = 0;
            int q = p + 1;
            while (q < nf && tf[q].kind == T_SPACE) q++;
            if (q < nf && tf[q].kind == T_DOT) {        /* [dbo].[Person]: the table is the last part */
                q++;
                while (q < nf && tf[q].kind == T_SPACE) q++;
                if (q < nf && (tf[q].kind == T_WORD || tf[q].kind == T_QUOTED)) {
                    sqltok_name(sql, &tf[q], tbl, (int)sizeof tbl);
                    q++;
                }
            }
            while (q < nf && tf[q].kind == T_SPACE) q++;
            if (q < nf && sqltok_is_kw_at(sql, &tf[q], "AS")) { q++; while (q < nf && tf[q].kind == T_SPACE) q++; }
            if (q < nf && (tf[q].kind == T_WORD || tf[q].kind == T_QUOTED) &&
                !(tf[q].kind == T_WORD && dat_sql_is_kw(sql + tf[q].a, tf[q].b - tf[q].a, dialect)))
                sqltok_name(sql, &tf[q], al, (int)sizeof al);
            if (!tbl[0]) continue;
            int dup = 0;
            for (int i = 0; i < c->nalias; i++) if (ng_ci_eq(c->aliasName[i], al[0] ? al : tbl, (int)strlen(al[0] ? al : tbl)) &&
                                                    (int)strlen(c->aliasName[i]) == (int)strlen(al[0] ? al : tbl)) dup = 1;
            if (dup) { j = p; continue; }
            snprintf(c->aliasName[c->nalias], NG_NAME_MAX, "%s", al[0] ? al : tbl);
            snprintf(c->aliasTo[c->nalias],   NG_NAME_MAX, "%s", tbl);
            c->nalias++;
            j = p;
        }
        if ((size_t)tf[nf-1].b <= from) break;      /* no progress: stop rather than spin */
        from = (size_t)tf[nf-1].b;
        int keep = nf < DAT_QT_CARRY ? nf : DAT_QT_CARRY;
        memmove(tf, tf + (nf - keep), sizeof(dat_tok) * (size_t)keep);
        ncarry = keep;
    }
#undef DAT_QT_CARRY

    /* the walk-back, folded: the nearest break token says what is expected - a
       table after FROM, a column after a query keyword, nothing after a ';' -
       and the nearest plain name after that break is the statement's object.
       A keyword only decides what is expected when nothing nearer has already
       (the dot above sets IQ_COLUMN before this runs, as in the old walk). */
    if (brk > 0 && c->kind == IQ_NONE) c->kind = brk;
    if (havePlain && (size_t)plain.a >= brkEnd) {
        int l = ng_min(plain.b - plain.a, (int)sizeof(c->table) - 1);
        memcpy(c->table, sql + plain.a, (size_t)l); c->table[l] = 0;
    }
    if (c->kind == IQ_NONE) c->kind = IQ_KEYWORD;
#undef DAT_QT_TAIL
}


int sqlci_prefix(const char* name, const char* pre) {
    while (*pre) {
        char a = *name, b = *pre;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
        name++; pre++;
    }
    return 1;
}


void sqlcand_add(dat_cand* pool, int* n, const char* name,
                                          const char* owner, const char* detail, int kind, const char* word) {
    if (*n >= DAT_CAND_POOL || !name || !name[0]) return;
    if (word && word[0] && !sqlci_prefix(name, word)) return;
    dat_cand* c = &pool[(*n)++];
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->owner, sizeof(c->owner), "%s", owner ? owner : "");
    snprintf(c->detail, sizeof(c->detail), "%s", detail ? detail : "");
    c->kind = kind;
    c->exact = (word && word[0] && ng_ci_eq(name, word, (int)strlen(word)) &&
                (int)strlen(name) == (int)strlen(word)) ? 1 : 0;
}


int sqlstmt_names_table(const dat_qctx* c, const char* owner) {
    if (!owner || !owner[0]) return 0;
    size_t lo = strlen(owner);
    const char* want[DAT_ALIAS_MAX + 1];
    int nw = 0;
    if (c->table[0]) want[nw++] = c->table;
    for (int i = 0; i < c->nalias && nw < DAT_ALIAS_MAX + 1; i++) want[nw++] = c->aliasTo[i];
    for (int i = 0; i < nw; i++)
        if (strlen(want[i]) == lo && ng_ci_eq(owner, want[i], (int)lo)) return 1;
    return 0;
}


int sqlcand_before(const dat_cand* a, const dat_cand* b) {
    if (a->rank != b->rank) return a->rank < b->rank;
    for (int i = 0; a->name[i] || b->name[i]; i++) {
        char x = a->name[i], y = b->name[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return x < y;
    }
    return 0;
}


/* In schema-qualified mode ("dbo.") only the schema's own objects are on
   offer; anywhere else every object is. */
static int sqlobj_in_qual_schema(const dat_qctx* c, const dat_objref* o) {
    if (!c->qualSchema || !c->qualifier[0]) return 1;
    size_t l = strlen(c->qualifier);
    return o->schema && strlen(o->schema) == l && ng_ci_eq(o->schema, c->qualifier, (int)l);
}


/* The likely-next lists: small on purpose. The whole keyword table (177 words
   in T-SQL) is not what a person typing after "SELECT MAX(UnitPrice)" or after
   "FROM Person" reaches for; the curated dozen is. Multi-word entries ("GROUP
   BY", "INNER JOIN") are offered as one candidate - the pair is what the
   grammar wants next, and the prefix filter still works ("g" finds GROUP BY).
   Sorted, so the order a list is read in is the order it is written in. */
static const char* const sqlNextTsql[] = {
    "CROSS JOIN", "FROM", "FULL JOIN", "GROUP BY", "HAVING", "INNER JOIN",
    "JOIN", "LEFT JOIN", "ORDER BY", "RIGHT JOIN", "UNION", "WHERE"
};
static const char* const sqlNextSqlite[] = {
    "CROSS JOIN", "FROM", "FULL JOIN", "GROUP BY", "HAVING", "INNER JOIN",
    "JOIN", "LEFT JOIN", "LIMIT", "ORDER BY", "RIGHT JOIN", "UNION", "WHERE"
};


const char* const* dat_sql_next_keywords(int* n, int dialect) {
    if (dialect == NG_DIALECT_TSQL) { *n = (int)(sizeof(sqlNextTsql)   / sizeof(char*)); return sqlNextTsql;   }
    *n = (int)(sizeof(sqlNextSqlite) / sizeof(char*)); return sqlNextSqlite;
}


int dat_sql_complete(const dat_qctx* c, const dat_objref* objs, int nobjs,
                                               int dialect, dat_cand* out, int max) {
    dat_cand pool[DAT_CAND_POOL];
    int tot = 0;
    const char* word = c->word;

    int kw = 0, ty = 0, fn = 0, ob = 0, col = 0, pr = 0;
    switch (c->kind) {
        case IQ_TABLE:  ob = 1; break;
        case IQ_ALIAS:  ob = 1; break;
        case IQ_PROC:   pr = 1; break;
        case IQ_COLUMN:
            /* after a dot only members of that thing are offered: offering
               global functions after "p." puts names on screen that cannot be
               what the user is typing. A dot after a schema ("dbo.") means the
               schema's objects; after a table or alias, its columns. Unqualified,
               a column position - SELECT list, WHERE, ON, SET - is columns and
               functions: a table name is never a completion there, and offering
               one after WHERE buries the wanted column under the catalog. */
            if (c->qualifier[0]) { if (c->qualSchema) ob = 1; else col = 1; }
            else { fn = 1; col = 1; }
            break;
        case IQ_DATABASE: break;
        default:        kw = 1; ty = 1; fn = 1; ob = 1; break;
    }

    if (kw) { int n = 0; const char* const* l = dat_sql_keywords(&n, dialect); for (int i = 0; i < n; i++) sqlcand_add(pool, &tot, l[i], NULL, NULL, SC_KEYWORD, word); }
    if (ty) { int n = 0; const char* const* l = dat_sql_types(&n, dialect);    for (int i = 0; i < n; i++) sqlcand_add(pool, &tot, l[i], NULL, NULL, SC_TYPE, word); }
    if (fn) { int n = 0; const char* const* l = dat_sql_functions(&n, dialect);for (int i = 0; i < n; i++) sqlcand_add(pool, &tot, l[i], NULL, "()", SC_FUNCTION, word); }

    /* The likely-next keywords. A select-list caret ("SELECT MAX(UnitPrice) f")
       offers the curated list too, below the columns and functions, filtered
       by the caret word - typing "f" surfaces FROM, so a prefix that matches no
       column still offers something. After a table reference the
       sentence has already made ("... FROM Person" and the caret), the clause
       and join words are what comes next; with no table named yet the next word
       is a table name, so the keywords wait. A qualified position ("p.") is
       member access, not a sentence position: no keywords there. */
    int nx = 0;
    if (!c->qualifier[0]) {
        if (c->kind == IQ_COLUMN) nx = 1;
        else if (c->kind == IQ_TABLE && c->table[0]) nx = 1;
    }
    if (nx) { int n = 0; const char* const* l = dat_sql_next_keywords(&n, dialect); for (int i = 0; i < n; i++) sqlcand_add(pool, &tot, l[i], NULL, NULL, SC_NEXTKW, word); }

    /* what a qualifier selects: p.Title means the columns of the table p names
       (or the table p is an alias for). An unknown qualifier contributes
       nothing - inventing columns for it would put wrong names on screen. */
    char qtab[NG_NAME_MAX];
    qtab[0] = 0;
    if (c->qualifier[0]) dat_sql_resolve(c, c->qualifier, qtab, (int)sizeof qtab);

    for (int i = 0; i < nobjs; i++) {
        const dat_objref* o = &objs[i];
        if (!o->name || !o->name[0]) continue;
        switch (o->kind) {
            case SC_TABLE: case SC_VIEW: case SC_OBJECT:
                if (ob && sqlobj_in_qual_schema(c, o)) sqlcand_add(pool, &tot, o->name, NULL, NULL, o->kind, word);
                break;
            case SC_PROCEDURE:
                /* EXEC names a procedure and nothing else: a table after EXEC
                   is not a completion a person wants on screen */
                if ((ob || pr) && sqlobj_in_qual_schema(c, o)) sqlcand_add(pool, &tot, o->name, NULL, NULL, o->kind, word);
                break;
            case SC_FUNCTION:
                if (fn && sqlobj_in_qual_schema(c, o)) sqlcand_add(pool, &tot, o->name, NULL, "()", o->kind, word);
                break;
            case SC_COLUMN:
                if (!col) break;
                if (c->qualifier[0]) {
                    if (!qtab[0]) break;
                    if (!o->owner || (!ng_ci_eq(o->owner, qtab, (int)strlen(qtab)) &&
                                      (int)strlen(o->owner) != (int)strlen(qtab))) break;
                }
                sqlcand_add(pool, &tot, o->name, o->owner, o->detail, SC_COLUMN, word);
                break;
            default: break;
        }
    }

    /* One order for every mixed list: the objects the statement already names, then
       their columns, then every other column, then functions, types, keywords, and
       last the likely-next words - alphabetical within a group. Alphabetical alone
       is unusable on a real database: a 300-table catalog buries the wanted column
       under 299 copies of the name. */
    for (int i = 0; i < tot; i++) {
        dat_cand* cd = &pool[i];
        switch (cd->kind) {
            case SC_TABLE: case SC_VIEW: case SC_PROCEDURE: case SC_OBJECT: cd->rank = 0; break;
            case SC_COLUMN: cd->rank = sqlstmt_names_table(c, cd->owner) ? 1 : 2; break;
            case SC_FUNCTION: case SC_TYPE: cd->rank = 3; break;
            case SC_NEXTKW: cd->rank = 5; break;
            default: cd->rank = 4; break;
        }
    }

    for (int i = 1; i < tot; i++) {               /* insertion sort: tot is small */
        dat_cand k = pool[i];
        int j = i - 1;
        while (j >= 0 && sqlcand_before(&k, &pool[j])) { pool[j + 1] = pool[j]; j--; }
        pool[j + 1] = k;
    }

    /* One entry per name. "UnitPrice" lives in six tables of the shipped
       catalog: the name is what the person is completing, not the table. The
       sort above put the
       best-ranked entry first (the one the statement names), so the first of each
       name survives with the owner and detail it was added with; later namesakes
       go. Case-insensitive, because the catalog mixes the cases it was written in. */
    for (int i = 1; i < tot; i++) {
        int dup = 0;
        for (int j = 0; j < i; j++)
            if (strlen(pool[j].name) == strlen(pool[i].name) &&
                ng_ci_eq(pool[i].name, pool[j].name, (int)strlen(pool[j].name))) { dup = 1; break; }
        if (dup) { for (int j = i; j < tot - 1; j++) pool[j] = pool[j + 1]; tot--; i--; }
    }
    /* an exact match goes first: typing "Title" with Title on offer means the
       user is finished typing it, and the first row is then already correct */
    for (int i = 0; i < tot; i++)
        if (pool[i].exact) { dat_cand k = pool[i]; for (int j = i; j > 0; j--) pool[j] = pool[j - 1]; pool[0] = k; break; }

    int m = ng_min(tot, max);
    for (int i = 0; i < m; i++) out[i] = pool[i];
    return tot;
}


/* The dark table, read as data: the live palette lives in an archive the data
   layer's own tests do not link (the Windows language suites carry the data
   object and nothing else), so a symbol here would leave them undefined. The
   editor seeds its run colors from the live palette itself; this is the
   contract's dark default, one color for every run kind, opaque by construction. */
ng_color dat_run_color(int run) {
    switch (run) {
        case RUN_KEYWORD: return th_darkT.syn_kw;
        case RUN_TYPE:    return th_darkT.syn_type;
        case RUN_FUNCTION:return th_darkT.syn_func;
        case RUN_STRING:  return th_darkT.syn_string;
        case RUN_NUMBER:  return th_darkT.syn_number;
        case RUN_COMMENT: return th_darkT.syn_comment;
        case RUN_VAR:     return th_darkT.syn_var;
        case RUN_OP:      return th_darkT.syn_op;
        case RUN_OBJECT:  return th_darkT.syn_obj;
        case RUN_BAD:     return th_darkT.err;
        default:          return th_darkT.text;
    }
}



#endif /* DAT_SQL_IMPL_DONE */
#endif /* DAT_SQL_IMPL */

#endif /* DAT_SQL_H */
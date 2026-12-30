/*
SQLon - dat_lint.h
Statement-level SQL diagnostics - the linter. Reads a script the way the rest
of the language layer reads it (the dat_sql.h tokenizer, the batch-separator
scan) and says what is wrong without executing anything: the red-underline
foundation for the editor.

The shape is the editor's, not a server's: the caller owns the document, the
dialect and the buffers, and gets diagnostics it can draw. No allocation, no
static state - every buffer is the caller's, as in dat_sql.h.

Rules v1 - few and solid, on purpose:
  DAT_LIT_UNTERM_*   a string, block comment or quoted name that never closes
                     (the lexer's own T_BAD spans - nothing is guessed here)
  DAT_PAREN_*        parentheses that do not balance inside a statement, cut
                     with the batch-separator heuristic and at ';'
  DAT_CAT_*          unknown table/column against a loaded dat_obj catalog -
                     only when the catalog can prove the name absent, and only
                     behind checkCatalog (see below)

Catalog rules are conservative by contract, because a lazy catalog lies by
omission: a table the explorer never expanded looks exactly like a table that
does not exist. A name is reported only when
  - exactly one Tables folder in the whole tree is marked loaded and holds
    children (zero, or more than one: the scope is unclear, nothing is said),
  - the name is not a keyword/type/function of the dialect, not a CTE the
    statement defines itself, and not a call - fn(x) may be a table-valued
    function, which is not in the Tables folder.
  - a bracketed, quoted or backticked segment reads as the bare name inside
    it: [dbo].[Orders], "dbo"."Orders" and dbo.Orders are one reference, and
    [tbl] and tbl are the same table.
  - a name spanning a database (db.schema.table) is never checked: the tree
    carries no list of schemas and the name may point at a database this
    catalog does not describe, so absence cannot be proved.
  - a schema-qualified name (schema.table) is checked only when the loaded
    scope proves the schema - a loaded table carries it in its schema field.
    A schema with no loaded tables is not proved, and nothing is said.
  - for columns: the qualifier resolves to a table in that one scope whose
    Columns folder is loaded, and unqualified names are never checked.
checkCatalog exists because even that is only as true as the caller's promise
that the catalog describes the database this script targets; pass 0 to run the
lexical rules alone. The app sets loaded=1 after expanding a node whether the
expansion succeeded or not, so an empty loaded folder is not believed to mean
"no tables": a folder only counts with children.

Position: dat_pos is 1-based line and 1-based codepoint column (a \r in a CRLF
document counts as a character of the line it ends). Ranges are byte offsets
[a,b), the same spans the tokenizer reports.
*/
#ifndef DAT_LINT_H
#define DAT_LINT_H

#include "ng_common.h"
#include "dat_sql.h"

/* the catalog node: full definition in dat_db.h; the linter only reads the tree */
typedef struct dat_obj dat_obj;

typedef struct { int line, col; } dat_pos;      /* 1-based, see above */
typedef struct { int a, b; } dat_range;         /* byte offsets [a,b) */

/* LSP DiagnosticSeverity numbers, so a future server mapping is trivial */
enum { DAT_LINT_ERROR = 1, DAT_LINT_WARNING = 2, DAT_LINT_INFO = 3 };

enum {
    DAT_LIT_UNTERM_STRING = 1,     /* a string literal that never closes      */
    DAT_LIT_UNTERM_COMMENT,        /* a block comment that never closes       */
    DAT_LIT_UNTERM_QUOTED,         /* a "name, `name or [name that never closes */
    DAT_PAREN_UNCLOSED,            /* a '(' the statement never closes        */
    DAT_PAREN_STRAY,               /* a ')' with no '(' before it             */
    DAT_CAT_UNKNOWN_TABLE,         /* absent from a loaded catalog scope      */
    DAT_CAT_UNKNOWN_COLUMN         /* absent from a loaded table's columns    */
};

#define DAT_LINT_MSG_MAX 160

typedef struct {
    dat_range range;               /* byte span of the problem, [a,b) */
    dat_pos start, end;            /* the same span as line/col (end exclusive) */
    int sev;                       /* DAT_LINT_* */
    int rule;                      /* DAT_LIT_* / DAT_PAREN_* / DAT_CAT_* */
    char msg[DAT_LINT_MSG_MAX];
} dat_diag;

/* a short name for a rule id, for anything that shows rule ids */
const char* dat_lint_rule_name(int rule);

/* Scan the whole document. `catalog` may be NULL; `checkCatalog` must be 1
   for the catalog rules to run (see the header comment - the flag is the
   caller's promise that the catalog is the right database). Returns the total
   number of diagnostics found; out[] receives the first `cap` of them. */
int dat_lint_scan(const char* sql, size_t len, int dialect,
                  const dat_obj* catalog, int checkCatalog,
                  dat_diag* out, int cap);

#endif /* DAT_LINT_H */

#ifdef DAT_LINT_IMPL
#ifndef DAT_LINT_IMPL_DONE
#define DAT_LINT_IMPL_DONE

#include "dat_db.h"   /* the dat_obj tree the catalog rules walk */

/* ---- limits (working set, not a contract on the document) ---- */
#define DAT_LINT_MAX_CUTS   256    /* batch separators remembered per scan   */
#define DAT_LINT_MAX_PARENS  64    /* open parentheses tracked per statement */
#define DAT_LINT_MAX_LOCALS  32    /* CTE names and aliases per statement    */
#define DAT_LINT_WINDOW   (NG_SQL_MAXTOK * 16)   /* bytes per lex window     */

/* ---- window seams ----
   dat_sql_lex clamps a token at the window edge: a literal that crosses the
   edge comes back T_BAD, and a word crosses as two words. At a seam neither
   is yet a verdict - "unterminated" may only mean "longer than the window".
   These walk the lexer's own rules to the letter, so a literal that merely
   crosses the edge is not reported, one that runs to the end of the document
   is, and a split word is re-read whole instead of checked in half. */

/* the true end of the literal or comment starting at a: len when it never closes.
   *closed (when given) answers the question the offset cannot: does the construct
   close inside the document? "ends at len" is not "closes at len" - a literal
   whose close is the document's last bytes still closes, and only the walk's own
   answer may call one unterminated. */
static size_t lintLitEnd(const char* sql, size_t len, int dialect, size_t a, int* closed) {
    char c = sql[a];
    if (closed) *closed = 1;
    if (c == '-' && a + 1 < len && sql[a+1] == '-') {
        size_t i = a;
        while (i < len && sql[i] != '\n') i++;
        return i;                          /* the newline ends it, and is not part of it */
    }
    if (c == '/' && a + 1 < len && sql[a+1] == '*') {
        size_t i = a + 2;
        while (i + 1 < len) {
            if (sql[i] == '*' && sql[i+1] == '/') return i + 2;
            i++;
        }
        if (closed) *closed = 0;
        return len;
    }
    if (c == '\'' ||
        ((c == 'x' || c == 'X') && a + 1 < len && sql[a+1] == '\'') ||
        (dialect == NG_DIALECT_TSQL && (c == 'N' || c == 'n') && a + 1 < len && sql[a+1] == '\'')) {
        size_t i = a;
        if (sql[i] != '\'') i++;           /* prefix character */
        i++;                               /* opening quote */
        while (i < len) {
            if (sql[i] == '\'') {
                if (i + 1 < len && sql[i+1] == '\'') { i += 2; continue; }   /* '' inside */
                return i + 1;
            }
            i++;
        }
        if (closed) *closed = 0;
        return len;
    }
    if (c == '"' || c == '`' || c == '[') {
        char close = (c == '[') ? ']' : c;
        size_t i = a + 1;
        while (i < len && sql[i] != close) i++;
        if (i >= len && closed) *closed = 0;
        return (i < len) ? i + 1 : len;
    }
    return a + 1;                          /* not a literal: the token is one byte */
}

/* the true end of a word or variable: identifier characters run on */
static size_t lintWordEnd(const char* sql, size_t len, size_t b) {
    while (b < len && ng_is_ident_char(sql[b])) b++;
    return b;
}

/* the true end of a number: digits, a hex tail, a fraction, an exponent */
static size_t lintNumEnd(const char* sql, size_t len, size_t b) {
    while (b < len) {
        char d = sql[b];
        if (ng_is_digit(d) || (d >= 'a' && d <= 'f') || (d >= 'A' && d <= 'F') ||
            d == 'x' || d == 'X' || d == '.') { b++; continue; }
        if ((d == 'e' || d == 'E') && b + 1 < len &&
            (sql[b+1] == '+' || sql[b+1] == '-')) { b += 2; continue; }
        break;
    }
    return b;
}

/* ---- byte offset -> (line, col) ---- */
typedef struct {
    const char* sql;
    size_t len;
    size_t cur;          /* bytes already scanned */
    int    line;         /* 1-based line number of cur */
    size_t lineStart;    /* first byte of that line */
} dat_linecur;

static void dat_linecur_init(dat_linecur* c, const char* sql, size_t len) {
    c->sql = sql; c->len = len; c->cur = 0; c->line = 1; c->lineStart = 0;
}

/* Move the cursor to byte offset off and report (line, col) there. The cursor
   only moves forward; an offset behind it resets and rescans from the start of
   the document. Offsets past the end are clamped. */
static void dat_linecur_to(dat_linecur* c, size_t off, dat_pos* out) {
    if (off > c->len) off = c->len;
    if (off < c->cur) { c->cur = 0; c->line = 1; c->lineStart = 0; }
    while (c->cur < off) {
        if (c->sql[c->cur] == '\n') { c->line++; c->lineStart = c->cur + 1; }
        c->cur++;
    }
    int col = 1;
    for (size_t i = c->lineStart; i < off; ) {
        size_t step = (size_t)ng_u8_len((unsigned char)c->sql[i]);
        i += step ? step : 1;
        col++;
    }
    out->line = c->line;
    out->col = col;
}

static const char* const datLintRuleNames[] = {
    "", "unterminated string literal", "unterminated comment",
    "unterminated quoted identifier", "unbalanced parenthesis", "stray ')'",
    "unknown table", "unknown column"
};

const char* dat_lint_rule_name(int rule) {
    int n = (int)(sizeof(datLintRuleNames) / sizeof(char*));
    if (rule < 1 || rule >= n) return "(rule)";
    return datLintRuleNames[rule];
}

/* ---- catalog helpers: read the tree, say nothing when it cannot prove a name
   absent ---- */

/* Count the Tables folders a tree agrees on. A folder counts only when marked
   loaded and holding children: loaded=1 is set by the app after an expansion
   even when the expansion failed, and an empty folder that cannot be believed
   is a false "no tables exist" waiting to happen. */
static const dat_obj* lintFindTables(const dat_obj* n, int* count, const dat_obj* last) {
    if (!n) return last;
    if (n->kind == OK_TABLES && n->loaded && n->nchild > 0) { (*count)++; last = n; }
    for (int i = 0; i < n->nchild; i++) last = lintFindTables(n->child[i], count, last);
    return last;
}

static int lintNameEq(const dat_obj* o, const char* name) {
    int l = (int)strlen(name);
    return l > 0 && (int)strlen(o->name) == l && ng_ci_eq(o->name, name, l);
}

static const dat_obj* lintFindTable(const dat_obj* scope, const char* name) {
    for (int i = 0; i < scope->nchild; i++) {
        const dat_obj* c = scope->child[i];
        if ((c->kind == OK_TABLE || c->kind == OK_VIEW) && lintNameEq(c, name)) return c;
    }
    return NULL;
}

/* Does the loaded scope prove the schema exists? The tree carries no list of
   schemas - a schema is a field on each table it holds - so the only proof is
   a loaded table that carries it. A schema with no loaded tables of its own
   is not proved, and a name carrying it says nothing: the folder being
   loaded proves which tables exist, not which schemas do. */
static int lintSchemaKnown(const dat_obj* scope, const char* schema) {
    int l = (int)strlen(schema);
    if (!l) return 0;
    for (int i = 0; i < scope->nchild; i++) {
        const dat_obj* c = scope->child[i];
        if ((c->kind == OK_TABLE || c->kind == OK_VIEW) && c->schema[0] &&
            (int)strlen(c->schema) == l && ng_ci_eq(c->schema, schema, l))
            return 1;
    }
    return 0;
}

/* the loaded Columns folder of a table, or NULL: no columns, nothing to say */
static const dat_obj* lintColumnsFolder(const dat_obj* table) {
    for (int i = 0; i < table->nchild; i++)
        if (table->child[i]->kind == OK_COLUMNS && table->child[i]->loaded &&
            table->child[i]->nchild > 0)
            return table->child[i];
    return NULL;
}

static int lintHasColumn(const dat_obj* cols, const char* name) {
    for (int i = 0; i < cols->nchild; i++)
        if (cols->child[i]->kind == OK_COLUMN && lintNameEq(cols->child[i], name)) return 1;
    return 0;
}

/* ---- scan state ---- */
typedef struct {
    const char* sql; size_t len; int dialect;
    const dat_obj* scope;           /* the one loaded Tables folder, or NULL */
    dat_linecur* lc;
    dat_diag* out; int cap; int nfound;

    size_t stmtStart;               /* first byte of the statement window */
    int depth, nParen, parenOver;   /* open parens; parenOver: more than the stack holds */
    size_t paren[DAT_LINT_MAX_PARENS];

    int expTable;                   /* FROM/JOIN/UPDATE/INTO seen: a name owed */
    int expCte;                     /* WITH seen: the next name is a CTE, not a table */
    int pendAct, pendDots;          /* the table name being read, and its dots */
    char pendName[NG_NAME_MAX];     /* the segment the reference ends on      */
    char pendSchema[NG_NAME_MAX];   /* the segment before it, when there was one */
    int pendA, pendB;               /* its byte span */
    int aliasPend;                  /* 2: AS seen, the alias is the next name */
    char aliasNow[NG_NAME_MAX];     /* the table the pending alias renames */
    int sawSelect;                  /* a SELECT has been read in this statement */
    char locals[DAT_LINT_MAX_LOCALS][NG_NAME_MAX]; int nLoc;   /* CTE names */
    char aliasAs[DAT_LINT_MAX_LOCALS][NG_NAME_MAX];             /* alias ... */
    char aliasTo[DAT_LINT_MAX_LOCALS][NG_NAME_MAX];   int nAls; /* -> table   */
} lintCtx;

static void lintEmit(lintCtx* c, int a, int b, int sev, int rule, const char* fmt, ...) {
    c->nfound++;
    if (!c->out || c->nfound > c->cap) return;
    dat_diag* d = &c->out[c->nfound - 1];
    d->range.a = a; d->range.b = b;
    dat_linecur_to(c->lc, (size_t)a, &d->start);
    dat_linecur_to(c->lc, (size_t)b, &d->end);
    d->sev = sev; d->rule = rule;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->msg, sizeof d->msg, fmt, ap);
    va_end(ap);
}

static void lintReset(lintCtx* c, size_t nextStart) {
    c->stmtStart = nextStart;
    c->depth = 0; c->nParen = 0; c->parenOver = 0;
    c->expTable = 0; c->expCte = 0; c->pendAct = 0; c->pendDots = 0; c->aliasPend = 0; c->sawSelect = 0;
    c->pendName[0] = 0; c->pendSchema[0] = 0; c->aliasNow[0] = 0;
    c->nLoc = 0; c->nAls = 0;
}

static int lintIsNameTok(const dat_tok* t) { return t->kind == T_WORD || t->kind == T_QUOTED; }

/* is this word a language word in this dialect, not somebody's name? */
static int lintIsLangWord(lintCtx* c, const char* w) {
    int l = (int)strlen(w);
    return dat_sql_is_kw(w, l, c->dialect) || dat_sql_is_type(w, l, c->dialect) ||
           dat_sql_is_func(w, l, c->dialect);
}

static void lintAddLocal(lintCtx* c, const char* name) {
    if (c->nLoc < DAT_LINT_MAX_LOCALS)
        snprintf(c->locals[c->nLoc++], NG_NAME_MAX, "%s", name);
}

static int lintIsLocal(lintCtx* c, const char* name) {
    int l = (int)strlen(name);
    for (int i = 0; i < c->nLoc; i++)
        if ((int)strlen(c->locals[i]) == l && ng_ci_eq(c->locals[i], name, l)) return 1;
    return 0;
}

static void lintAddAlias(lintCtx* c, const char* alias, const char* table) {
    if (c->nAls < DAT_LINT_MAX_LOCALS) {
        snprintf(c->aliasAs[c->nAls], NG_NAME_MAX, "%s", alias);
        snprintf(c->aliasTo[c->nAls], NG_NAME_MAX, "%s", table);
        c->nAls++;
    }
}

/* The pending table reference is answered by the token that arrives after it
   (NULL at the end of the text): whether it is a call, whether it sets an
   alias - and with the catalog on, whether the table is in the loaded scope. */
static void lintEvalTable(lintCtx* c, const dat_tok* follow) {
    if (!c->pendAct) return;
    char name[NG_NAME_MAX];
    int a = c->pendA, b = c->pendB;
    snprintf(name, sizeof name, "%s", c->pendName);
    c->pendAct = 0;

    int fk = follow ? follow->kind : T_SEMI;
    /* "FROM t AS p": the alias is the next name; "FROM t p": it is this one */
    if (follow && follow->kind == T_WORD && sqltok_word_is(c->sql, follow, "AS")) {
        c->aliasPend = 2;
        snprintf(c->aliasNow, sizeof c->aliasNow, "%s", name);
    } else if (follow && lintIsNameTok(follow)) {
        char al[NG_NAME_MAX];
        sqltok_name(c->sql, follow, al, sizeof al);
        if (!lintIsLangWord(c, al)) lintAddAlias(c, al, name);
    }

    if (!c->scope) return;
    if (c->pendDots >= 2) return;                 /* db.schema.table: another database's name, absence cannot be proved */
    if (fk == T_LPAREN) return;                   /* fn(x): a call; a TVF is not in Tables */
    if (lintIsLangWord(c, name)) return;          /* a language word is not a table name here */
    if (lintIsLocal(c, name)) return;             /* a CTE the statement defines itself */
    if (c->pendDots == 1 && !lintSchemaKnown(c->scope, c->pendSchema))
        return;                                   /* schema.table: the scope does not carry that schema */
    if (!lintFindTable(c->scope, name))
        lintEmit(c, a, b, DAT_LINT_WARNING, DAT_CAT_UNKNOWN_TABLE, "unknown table '%s'", name);
}

/* A qualified reference a.b: only say anything when the qualifier resolves to
   a table in the loaded scope whose column list is loaded - a derived table,
   a CTE or an unresolved qualifier says nothing. */
static void lintEvalCol(lintCtx* c, const dat_tok* q, const dat_tok* n) {
    if (!c->scope) return;
    char col[NG_NAME_MAX], qual[NG_NAME_MAX], tbl[NG_NAME_MAX];
    sqltok_name(c->sql, n, col, sizeof col);
    sqltok_name(c->sql, q, qual, sizeof qual);
    if (!col[0] || lintIsLangWord(c, col)) return;
    /* a call: the name is a function of the qualifier, not a column read */
    {
        size_t j = (size_t)n->b;
        while (j < c->len && (c->sql[j] == ' ' || c->sql[j] == '\t' ||
                              c->sql[j] == '\r' || c->sql[j] == '\n')) j++;
        if (j < c->len && c->sql[j] == '(') return;
    }
    if (lintIsLocal(c, qual)) return;
    {
        char* r = tbl;
        int found = 0;
        int ql = (int)strlen(qual);
        for (int i = 0; i < c->nAls; i++)
            if ((int)strlen(c->aliasAs[i]) == ql && ng_ci_eq(c->aliasAs[i], qual, ql)) {
                snprintf(r, sizeof tbl, "%s", c->aliasTo[i]); found = 1; break;
            }
        if (!found) snprintf(r, sizeof tbl, "%s", qual);
        const dat_obj* t = lintFindTable(c->scope, r);
        if (!t) return;
        const dat_obj* cols = lintColumnsFolder(t);
        if (!cols) return;
        if (!lintHasColumn(cols, col))
            lintEmit(c, n->a, n->b, DAT_LINT_WARNING, DAT_CAT_UNKNOWN_COLUMN,
                     "unknown column '%s' of table '%s'", col, t->name);
    }
}

static void lintEndStmt(lintCtx* c, size_t nextStart) {
    if (c->depth > 0) {
        if (c->parenOver)
            lintEmit(c, (int)c->stmtStart, (int)c->stmtStart + 1, DAT_LINT_ERROR,
                     DAT_PAREN_UNCLOSED,
                     "unbalanced parenthesis: more than %d open at once", DAT_LINT_MAX_PARENS);
        else
            for (int i = 0; i < c->nParen; i++)
                lintEmit(c, (int)c->paren[i], (int)c->paren[i] + 1, DAT_LINT_ERROR,
                         DAT_PAREN_UNCLOSED, "unbalanced parenthesis: no matching ')'");
    }
    lintReset(c, nextStart);
}

int dat_lint_scan(const char* sql, size_t len, int dialect,
                  const dat_obj* catalog, int checkCatalog,
                  dat_diag* out, int cap)
{
    dat_linecur lc;
    dat_linecur_init(&lc, sql, len);

    lintCtx c;
    memset(&c, 0, sizeof c);
    c.sql = sql; c.len = len; c.dialect = dialect;
    c.lc = &lc; c.out = out; c.cap = cap;
    lintReset(&c, 0);

    /* the one Tables folder the whole tree agrees on, or nothing is said */
    if (checkCatalog && catalog) {
        int nTables = 0;
        const dat_obj* scope = lintFindTables(catalog, &nTables, NULL);
        c.scope = (nTables == 1) ? scope : NULL;
    }

    /* batch separators: where each GO line starts. The scan itself decides
       what a GO line is (a comment-free line holding just GO and a count),
       so nothing here re-guesses it. */
    size_t cut[DAT_LINT_MAX_CUTS];
    int ncut = 0, cutIdx = 0;
    {
        dat_sql_scan g;
        dat_sql_scan_begin(&g, sql, len, dialect);
        size_t at, next; int send, bad;
        while (ncut < DAT_LINT_MAX_CUTS && dat_sql_scan_next(&g, &at, &next, &send, &bad))
            cut[ncut++] = at;
    }

    /* the significant-token tail: s1 most recent, then s2. T_SPACE is the
       "nothing yet" marker: space and comment never shift the tail. */
    dat_tok s1 = { -1, -1, T_SPACE }, s2 = { -1, -1, T_SPACE };

    /* the token window, walked in chunks: state (statement cut, paren depth,
       name reads) survives the seams, so a script of any length is one pass */
    dat_tok t[NG_SQL_MAXTOK];
    size_t from = 0;
    while (from < len) {
        size_t to = from + DAT_LINT_WINDOW;
        if (to > len) to = len;
        int nt = dat_sql_lex(sql, from, to, dialect, t, NG_SQL_MAXTOK);
        if (nt < 0) nt = 0;
        for (int i = 0; i < nt; i++) {
            dat_tok* tk = &t[i];

            /* a batch separator line: the statement behind us is over */
            while (cutIdx < ncut && (size_t)tk->a >= cut[cutIdx]) {
                lintEvalTable(&c, NULL);
                lintEndStmt(&c, cut[cutIdx]);
                cutIdx++;
            }

            /* an unterminated literal is the last token of the window, and its
               verdict waits for the seam check below: at a seam "unterminated"
               may only mean "longer than the window" */
            if (tk->kind == T_BAD) continue;

            /* parentheses: every statement gets its own depth */
            if (tk->kind == T_LPAREN) {
                c.depth++;
                if (!c.parenOver && c.nParen < DAT_LINT_MAX_PARENS)
                    c.paren[c.nParen++] = (size_t)tk->a;
                else
                    c.parenOver = 1;
            } else if (tk->kind == T_RPAREN) {
                if (c.depth > 0) c.depth--;
                else lintEmit(&c, tk->a, tk->b, DAT_LINT_ERROR, DAT_PAREN_STRAY,
                              "stray ')': no matching '('");
            }

            if (tk->kind == T_SPACE || tk->kind == T_COMMENT) continue;

            /* AS p: the alias is the next name */
            if (c.aliasPend == 2) {
                if (lintIsNameTok(tk)) {
                    char al[NG_NAME_MAX];
                    sqltok_name(sql, tk, al, sizeof al);
                    if (!lintIsLangWord(&c, al)) lintAddAlias(&c, al, c.aliasNow);
                }
                c.aliasPend = 0;
            }

            /* a chained name (s.t.u): the read continues, not a new reference.
               The segment the read lands past becomes the reference's schema:
               the schema.table rule below reads it. */
            if (c.pendAct && lintIsNameTok(tk) && s1.kind == T_DOT) {
                snprintf(c.pendSchema, sizeof c.pendSchema, "%s", c.pendName);
                sqltok_name(sql, tk, c.pendName, sizeof c.pendName);
                c.pendA = tk->a; c.pendB = tk->b;
                s2 = s1; s1 = *tk;
                continue;
            }

            /* '.' is part of the name, not the token that answers it: a
               qualified reference owes its verdict until the token after the
               last segment (or the end of the statement) arrives. Answering it
               at the first dot read [db].[schema].[tbl] as a table named db -
               the false positive the qualified rules exist to avoid. */
            if (c.pendAct && tk->kind == T_DOT) {
                c.pendDots++;
                s2 = s1; s1 = *tk;
                continue;
            }

            /* the token after a pending table reference is not a continuation:
               answer the reference, then read this token */
            if (c.pendAct) lintEvalTable(&c, tk);

            /* a qualified reference a.b: the qualifier is the token before the dot */
            if (lintIsNameTok(tk) && s1.kind == T_DOT && lintIsNameTok(&s2) && !c.pendAct)
                lintEvalCol(&c, &s2, tk);

            /* WITH x AS (...): x is a name the statement defines itself, so the
               catalog rules must not ask for it; a WITH that is a table hint
               (WITH (NOLOCK)) is followed by '(' and claims nothing. This runs
               before the word block below, so the WITH token itself is not the
               name it claims - the next one is. */
            if (c.expCte) {
                c.expCte = 0;
                if (lintIsNameTok(tk)) {
                    char nm[NG_NAME_MAX];
                    sqltok_name(sql, tk, nm, sizeof nm);
                    lintAddLocal(&c, nm);
                }
            }

            /* start a table reference: the next name after FROM/JOIN/UPDATE/INTO.
               This runs before the keyword block below so the trigger token does
               not claim itself - the name owed is the one after it. */
            if (c.expTable && lintIsNameTok(tk)) {
                c.expTable = 0;
                sqltok_name(sql, tk, c.pendName, sizeof c.pendName);
                c.pendAct = 1; c.pendDots = 0;
                c.pendA = tk->a; c.pendB = tk->b;
            }

            if (tk->kind == T_WORD) {
                if (sqltok_word_is(sql, tk, "FROM") || sqltok_word_is(sql, tk, "JOIN") ||
                    sqltok_word_is(sql, tk, "UPDATE"))
                    c.expTable = 1;
                else if (sqltok_word_is(sql, tk, "INTO"))
                    c.expTable = c.sawSelect ? 0 : 1;   /* INSERT INTO t, not SELECT INTO t */
                else if (sqltok_word_is(sql, tk, "SELECT"))
                    c.sawSelect = 1;
                else if (sqltok_word_is(sql, tk, "WITH"))
                    c.expCte = 1;
            }

            s2 = s1; s1 = *tk;
        }

        /* where the next window starts. A window that filled its token cap may
           have bytes left over: the next one picks up at the last token's end.
           A token that crosses the seam is answered once, here: */
        size_t nextFrom = (nt > 0) ? (size_t)t[nt-1].b : to;
        if (nt < NG_SQL_MAXTOK) nextFrom = to;          /* window fully read */
        if (nt > 0) {
            dat_tok* last = &t[nt-1];
            size_t a = (size_t)last->a;
            int atEdge = ((size_t)last->b >= to && to < len);
            if (last->kind == T_BAD) {
                /* the lexer's verdict, at the window edge or at the end of the
                   document: the literal is answered once, here. Unterminated is
                   the walk's own answer - not "its end is len", which a literal
                   closing on the document's last byte also answers */
                int closed = 0;
                size_t te = lintLitEnd(sql, len, dialect, a, &closed);
                if (!closed) {
                    char q = sql[a];
                    int rule = DAT_LIT_UNTERM_STRING;
                    if (q == '/' && a + 1 < len && sql[a+1] == '*') rule = DAT_LIT_UNTERM_COMMENT;
                    else if (q == '"' || q == '`' || q == '[') rule = DAT_LIT_UNTERM_QUOTED;
                    lintEmit(&c, (int)a, (int)len, DAT_LINT_ERROR, rule, "%s",
                             dat_lint_rule_name(rule));
                    nextFrom = len;
                } else nextFrom = te;   /* closed past the edge: whole, and fine */
            } else if (atEdge && last->kind == T_COMMENT) {
                size_t te = lintLitEnd(sql, len, dialect, a, NULL);
                nextFrom = (te > to) ? te : to;         /* a line runs to its newline */
            } else if (atEdge && (last->kind == T_WORD || last->kind == T_VAR)) {
                size_t te = lintWordEnd(sql, len, to);
                nextFrom = (a > from) ? a : te;        /* re-read whole, or skip */
            } else if (atEdge && last->kind == T_NUMBER) {
                size_t te = lintNumEnd(sql, len, to);
                nextFrom = (a > from) ? a : te;
            }
        }
        if (nextFrom <= from) nextFrom = to;            /* never spin */
        from = nextFrom;
    }

    /* the document's end answers whatever is still pending */
    lintEvalTable(&c, NULL);
    lintEndStmt(&c, len);

    return c.nfound;
}

#endif /* DAT_LINT_IMPL_DONE */
#endif /* DAT_LINT_IMPL */
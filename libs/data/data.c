/*
SQLon - data.c
The one translation unit that builds libdata.a. Gate rule: DOC.md - single-header
modules, one gate per binary. This file defines all five DAT_<MODULE>_IMPL gates,
so `ar` sees one object exporting the whole data layer:

    dat_conn_* (dat_conn.h)           | dat_db_* (dat_db.h)
    dat_lint_* (dat_lint.h)           | dat_sql_* (dat_sql.h)
    dat_sql_keywords/types/functions (dat_keywords.h)

The tests stay self-contained where they must: test/sqlserver/sqlsrv_ours.c,
the single-TU TDS driver that cannot use the archive, defines the three gates it
needs in its own TU and links no archive. The test_rows suite takes its own copy
of this TU with -DNG_MAX_RESULT_ROWS=100 (see the Makefile).
*/
#define DAT_CONN_IMPL
#define DAT_DB_IMPL
#define DAT_KEYWORDS_IMPL
#define DAT_LINT_IMPL
#define DAT_SQL_IMPL

#include "dat_conn.h"
#include "dat_db.h"
#include "dat_keywords.h"
#include "dat_lint.h"
#include "dat_sql.h"

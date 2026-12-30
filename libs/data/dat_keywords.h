/*
SQLon - dat_keywords.h
Static, alphabetically sorted word lists used by the SQL lexer (dat_sql.h).
Lookups are binary searches keyed by (length, case-insensitive bytes).
*/
#ifndef DAT_KEYWORDS_H
#define DAT_KEYWORDS_H

/* The lookups below branch on NG_DIALECT_*: the header includes its own config
   rather than relying on dat_sql.h having been included first. */
#include "ng_config.h"

static const char* const dat_kw_tsql[] = {
	"ADD", "ALL", "ALTER", "AND", "ANY", "AS", "ASC", "AUTHORIZATION", "BACKUP", "BEGIN",
	"BETWEEN", "BREAK", "BROWSE", "BY", "CASCADE", "CASE", "CHECK", "CHECKPOINT", "CLOSE",
	"CLUSTERED", "COALESCE", "COLLATE", "COLUMN", "COMMIT", "COMPUTE", "CONSTRAINT", "CONTAINS",
	"CONTAINSTABLE", "CONTINUE", "CONVERT", "CREATE", "CROSS", "CURRENT", "CURRENT_DATE",
	"CURRENT_TIME", "CURRENT_TIMESTAMP", "CURRENT_USER", "CURSOR", "DATABASE", "DBCC",
	"DEALLOCATE", "DECLARE", "DEFAULT", "DELETE", "DENY", "DESC", "DISK", "DISTINCT",
	"DISTRIBUTED", "DOUBLE", "DROP", "DUMP", "ELSE", "END", "ERRLVL", "ESCAPE", "EXCEPT", "EXEC",
	"EXECUTE", "EXISTS", "EXIT", "EXTERNAL", "FETCH", "FILE", "FILLFACTOR", "FOR", "FOREIGN",
	"FREETEXT", "FREETEXTTABLE", "FROM", "FULL", "FUNCTION", "GOTO", "GRANT", "GROUP", "HAVING",
	"HOLDLOCK", "IDENTITY", "IDENTITYCOL", "IDENTITY_INSERT", "IF", "IN", "INDEX", "INNER",
	"INSERT", "INTERSECT", "INTO", "IS", "JOIN", "KEY", "KILL", "LEFT", "LIKE", "LINENO", "LOAD",
	"MERGE", "NATIONAL", "NOCHECK", "NONCLUSTERED", "NOT", "NULL", "NULLIF", "OF", "OFF",
	"OFFSETS", "ON", "OPEN", "OPENDATASOURCE", "OPENQUERY", "OPENROWSET", "OPENXML", "OPTION",
	"OR", "ORDER", "OUTER", "OVER", "PERCENT", "PLAN", "PRINT", "PROC", "PROCEDURE", "PUBLIC",
	"RAISERROR", "READ", "READTEXT", "RECONFIGURE", "REFERENCES", "REPLICATION", "RESTORE",
	"RESTRICT", "RETURN", "REVERT", "REVOKE", "RIGHT", "ROLLBACK", "ROWCOUNT", "ROWGUIDCOL",
	"RULE", "SAVE", "SCHEMA", "SECURITYAUDIT", "SELECT", "SESSION_USER", "SET", "SETUSER",
	"SHUTDOWN", "SOME", "STATISTICS", "SYSTEM_USER", "TABLE", "TABLESAMPLE", "TEXTSIZE", "THEN",
	"TO", "TOP", "TRAN", "TRANSACTION", "TRIGGER", "TRUNCATE", "TRY_CONVERT", "TSEQUAL", "UNION",
	"UNIQUE", "UPDATE", "UPDATETEXT", "USE", "USER", "VALUES", "VARYING", "VIEW", "WAITFOR",
	"WHEN", "WHERE", "WHILE", "WITH", "WITHIN", "WRITETEXT",
};
/* dat_kw_tsql: 177 entries */

static const char* const dat_typ_tsql[] = {
	"BIGINT", "BINARY", "BIT", "CHAR", "DATE", "DATETIME", "DATETIME2", "DATETIMEOFFSET",
	"DECIMAL", "FLOAT", "IMAGE", "INT", "INTEGER", "MONEY", "NCHAR", "NTEXT", "NUMERIC",
	"NVARCHAR", "REAL", "SMALLDATETIME", "SMALLINT", "SMALLMONEY", "SQL_VARIANT", "SYSNAME",
	"TEXT", "TIME", "TIMESTAMP", "TINYINT", "UNIQUEIDENTIFIER", "VARBINARY", "VARCHAR",
};
/* dat_typ_tsql: 31 entries */

static const char* const dat_fn_tsql[] = {
	"ABS", "ACOS", "APPNAME", "ASCII", "ASIN", "ATAN", "ATN2", "AVG", "CAST", "CBRT", "CEIL",
	"CEILING", "CHAR", "CHARINDEX", "CHOOSE", "COALESCE", "COLUMNPROPERTY", "COL_LENGTH",
	"COL_NAME", "COMPRESS", "CONCAT", "CONCAT_WS", "COS", "COT", "COUNT", "COUNT_BIG",
	"CURRENT_TIMESTAMP", "DATALENGTH", "DATEADD", "DATEDIFF", "DATEFROMPARTS", "DATENAME",
	"DATEPART", "DATETIMEOFFSETFROMPARTS", "DAY", "DB_ID", "DB_NAME", "DEGREES", "DENSE_RANK",
	"DIFFERENCE", "ELEMENT_AT", "ERROR_MESSAGE", "EXP", "FILEGROUP_NAME", "FILE_NAME",
	"FIRST_VALUE", "FLOOR", "FORMAT", "FULLTEXTSERVICEPROPERTY", "GETDATE", "GETUTCDATE",
	"HOST_ID", "HOST_NAME", "IIF", "ISDATE", "ISJSON", "ISNULL", "JSON_QUERY", "JSON_VALUE",
	"KEY_GUID", "LAST_VALUE", "LEN", "LOG", "LOG10", "LOWER", "LTRIM", "MAX", "MIN",
	"MIN_ACTIVE_ROWVERSION", "MONTH", "NEWID", "NEWSEQUENTIALID", "NTH_VALUE", "NTILE",
	"OBJECTPROPERTY", "OBJECT_ID", "OBJECT_NAME", "OBJECT_SCHEMA_NAME", "OPENJSON",
	"PERCENTILE_CONT", "PI", "POWER", "RADIANS", "RAND", "RANK", "REPLACE", "REPLICATE",
	"REVERSE", "ROUND", "ROW_NUMBER", "RTRIM", "SCHEMA_ID", "SCHEMA_NAME", "SECOND", "SESSION_ID",
	"SIGN", "SIN", "SOUNDEX", "SPACE", "SPLIT", "SQRT", "SQUARE", "STDEV", "STDEVP", "STRING_AGG",
	"STRING_ESCAPE", "SUBSTRING", "SUM", "SUSER_ID", "SUSER_NAME", "SYSDATETIME",
	"SYSUTCDATETIME", "TAN", "TSEQUAL", "UNICODE", "USER_NAME", "VAR", "VARP", "VIEWPROPERTY",
	"YEAR",
};
/* dat_fn_tsql: 120 entries */

static const char* const dat_kw_sqlite[] = {
	"ABORT", "ACTION", "ADD", "AFTER", "ALL", "ALTER", "ALWAYS", "ANALYZE", "AND", "AS", "ASC",
	"ATTACH", "AUTOINCREMENT", "BEFORE", "BEGIN", "BETWEEN", "BY", "CASCADE", "CASE", "CAST",
	"CHECK", "COLLATE", "COLUMN", "COMMIT", "CONFLICT", "CONSTRAINT", "CREATE", "CROSS",
	"CURRENT", "CURRENT_DATE", "CURRENT_TIME", "CURRENT_TIMESTAMP", "CURRENT_USER", "DATABASE",
	"DEFAULT", "DEFERRABLE", "DEFERRED", "DELETE", "DESC", "DETACH", "DISTINCT", "DO", "DROP",
	"EACH", "ELSE", "END", "ESCAPE", "EXCEPT", "EXCLUDE", "EXCLUSIVE", "EXISTS", "EXPLAIN",
	"FAIL", "FILTER", "FIRST", "FOLLOWING", "FOR", "FOREIGN", "FROM", "FULL", "GENERATED", "GLOB",
	"GROUP", "GROUPS", "HAVING", "IF", "IGNORE", "IMMEDIATE", "IN", "INDEX", "INDEXED",
	"INITIALLY", "INNER", "INSERT", "INSTEAD", "INTERSECT", "INTO", "IS", "ISNULL", "JOIN", "KEY",
	"LAST", "LEFT", "LIKE", "LIMIT", "MATCH", "NATURAL", "NO", "NOT", "NOTNULL", "NULL", "NULLS",
	"OF", "OFFSET", "ON", "OR", "ORDER", "OTHERS", "OUTER", "OVER", "PARTITION", "PLAN", "PRAGMA",
	"PRECEDING", "PRIMARY", "QUERY", "RAISE", "RANGE", "RECURSIVE", "REFERENCES", "REGEXP",
	"RELEASE", "RENAME", "REPLACE", "RESTRICT", "RETURN", "RETURNING", "RIGHT", "ROLLBACK", "ROW",
	"ROWS", "SAVEPOINT", "SELECT", "SET", "TABLE", "TEMP", "TEMPORARY", "THEN", "TIES", "TO",
	"TRANSACTION", "TRIGGER", "UNBOUNDED", "UNION", "UNIQUE", "UPDATE", "USING", "VACUUM",
	"VALUES", "VIEW", "VIRTUAL", "WHEN", "WHERE", "WINDOW", "WITH", "WITHOUT",
};
/* dat_kw_sqlite: 146 entries */

static const char* const dat_typ_sqlite[] = {
	"BLOB", "BOOLEAN", "CHAR", "DATE", "DATETIME", "DECIMAL", "DOUBLE", "FLOAT", "INT", "INTEGER",
	"NUMERIC", "REAL", "TEXT", "TINYINT", "VARCHAR",
};
/* dat_typ_sqlite: 15 entries */

static const char* const dat_fn_sqlite[] = {
	"ABS", "AVG", "CHANGES", "COALESCE", "CONCAT", "COUNT", "DATE", "DATETIME", "GLOB",
	"GROUP_CONCAT", "HEX", "IIF", "INSTR", "JULIANDAY", "LAST_INSERT_ROWID", "LENGTH", "LIKE",
	"LOWER", "LTRIM", "MAX", "MIN", "NULLIF", "PRINTF", "QUOTE", "RANDOM", "RANDOMBLOB",
	"REPLACE", "ROUND", "RTRIM", "SIGN", "SOUNDDEX", "SQLITE_VERSION", "STRFTIME", "SUBSTR",
	"SUBSTRING", "SUM", "TIME", "TOTAL", "TOTAL_CHANGES", "TRIM", "TYPEOF", "UNICODE", "UPPER",
};
/* dat_fn_sqlite: 43 entries */

/* The tables are also the completion source: a popup needs the entries, not just the
   "is this a keyword" answer. Names are upper case - what the highlighter compares against. */
/* declared here, defined under DAT_KEYWORDS_IMPL below */
const char* const* dat_sql_keywords(int* n, int d);
/* declared here, defined under DAT_KEYWORDS_IMPL below */
const char* const* dat_sql_types(int* n, int d);
/* declared here, defined under DAT_KEYWORDS_IMPL below */
const char* const* dat_sql_functions(int* n, int d);

/* ---- impl ----
   Exactly one TU per binary defines DAT_KEYWORDS_IMPL before including this header
   (see libs/data/README.md); elsewhere these are prototypes only and libdata.a
   answers the calls. */
#ifdef DAT_KEYWORDS_IMPL
#ifndef DAT_KEYWORDS_IMPL_DONE
#define DAT_KEYWORDS_IMPL_DONE

const char* const* dat_sql_keywords(int* n, int d) {
    if (d == NG_DIALECT_TSQL) { *n = (int)(sizeof(dat_kw_tsql)   / sizeof(char*)); return dat_kw_tsql;   }
    *n = (int)(sizeof(dat_kw_sqlite) / sizeof(char*)); return dat_kw_sqlite;
}


const char* const* dat_sql_types(int* n, int d) {
    if (d == NG_DIALECT_TSQL) { *n = (int)(sizeof(dat_typ_tsql)   / sizeof(char*)); return dat_typ_tsql;   }
    *n = (int)(sizeof(dat_typ_sqlite) / sizeof(char*)); return dat_typ_sqlite;
}


const char* const* dat_sql_functions(int* n, int d) {
    if (d == NG_DIALECT_TSQL) { *n = (int)(sizeof(dat_fn_tsql)   / sizeof(char*)); return dat_fn_tsql;   }
    *n = (int)(sizeof(dat_fn_sqlite) / sizeof(char*)); return dat_fn_sqlite;
}



#endif /* DAT_KEYWORDS_IMPL_DONE */
#endif /* DAT_KEYWORDS_IMPL */

#endif /* DAT_KEYWORDS_H */
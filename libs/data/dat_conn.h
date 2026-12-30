/*
SQLon - dat_conn.h
The saved connections and their one plain-text file. A record holds every
Connect-dialog field except the password - a claim about dat_conn_serialize,
the only producer of the bytes, not about discipline elsewhere. Everything
here is pure (list in memory, string in/out) except dat_conn_load/save, which
go through dat_file_read/dat_file_write like every other path - making dedup,
the cap, over-long values and the missing password testable without a screen.
*/
#ifndef DAT_CONN_H
#define DAT_CONN_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ng_config.h"
#include "dat_platform.h"

/* The same two choices the Connect dialog offers; named here (not in the UI
   header) so the record, the file and the form mean the same thing by the same
   number. */
enum { DAT_CONNT_SQLITE = 0, DAT_CONNT_TSQL = 1 };
enum { DAT_CONNA_SQL = 0, DAT_CONNA_WIN = 1 };

typedef struct {
    int  type;                        /* DAT_CONNT_*                          */
    int  auth;                        /* DAT_CONNA_* (TSQL only)              */
    int  encrypt;                     /* NG_ENC_* (TSQL only)                */
    int  port;                        /* TSQL: 0 = the default, or the lookup  */
    char file[NG_PATH_MAX];         /* SQLite: the database file             */
    /* host, or host\instance for the browser to resolve - not host,port, the
       Sybase/ODBC spelling: FreeTDS refuses it ("Server name not found in
       configuration files", measured). The port goes in its own field below. */
    char server[NG_NAME_MAX];       /* TSQL                                    */
    char database[NG_NAME_MAX];     /* TSQL: "" = the server's default       */
    char user[NG_NAME_MAX];         /* TSQL: "" = Windows authentication     */
} dat_connrec;

typedef struct {
    dat_connrec r[NG_CONN_MAX];    /* index 0 is the one used most recently */
    int n;
} dat_connl;

/* One connection's name on screen (dialog row, Connection-menu entry). A file
   is called by its path (its only name); a server by its address plus the named
   database - the string the status bar will say, said here first. */
/* declared here, defined under DAT_CONN_IMPL below */
void dat_conn_label(const dat_connrec* r, char* out, int n);
/* Two records are the same connection when typing either would reach the same
   place. The login is not part of identity (same server+database with a different
   account is still one connection). The port is (1433 vs 1444 on one host are two
   servers); the encryption level is not (it says how the trip is made, not where
   it goes). */
/* declared here, defined under DAT_CONN_IMPL below */
int dat_conn_same(const dat_connrec* a, const dat_connrec* b);
/* The file's whole text, newest first. Key=value lines a person can open and
   edit, with an entry findable by its address. The header comment is part of the
   format: a file with no comment invites someone to add a password to it. */
/* declared here, defined under DAT_CONN_IMPL below */
int dat_conn_serialize(const dat_connl* l, char* out, int cap);

/* declared here, defined under DAT_CONN_IMPL below */
int dat_conn_parse(const char* text, dat_connl* out, char* why, int whySz);
/* A connection that worked goes to the front; if already listed, its row moves
   rather than a duplicate appearing (two rows for one database make the older one
   a lie about how it was reached). `dropped`, when given, says an entry fell off
   the end of the list - worth reporting because the written file no longer holds it. */
/* declared here, defined under DAT_CONN_IMPL below */
void dat_conn_remember(dat_connl* l, dat_connrec r, int* dropped);
/* declared here, defined under DAT_CONN_IMPL below */
void dat_conn_forget(dat_connl* l, int i);
/* The file, read. A missing file is not a failure (a first run has none, and
   reporting that in the Messages panel would report something that never
   happened). Returns 0 = fully understood, 1 = not (reason given), 2 = no file,
   -1 = unreadable. */
/* declared here, defined under DAT_CONN_IMPL below */
int dat_conn_load(const char* path, dat_connl* out, char* text, int textCap, char* why, int whySz);
/* The file, written in one piece; the directory is made first so it appears on a
   first run without anyone creating anything. A refusal leaves the previous file
   alone: half a list is worse than the old list (a vanished connection can be
   typed again; a cut-in-half one cannot). */
/* declared here, defined under DAT_CONN_IMPL below */
int dat_conn_save(const char* path, const dat_connl* l, char* text, int textCap, char* why, int whySz);

/* ---- impl ----
   Exactly one TU per binary defines DAT_CONN_IMPL before including this header
   (see libs/data/README.md); elsewhere these are prototypes only and libdata.a
   answers the calls. */
#ifdef DAT_CONN_IMPL
#ifndef DAT_CONN_IMPL_DONE
#define DAT_CONN_IMPL_DONE

/* A record the reader can do anything with: it names a place. A section with a
   type but no address (or a file record with no file) is dropped, not kept as an
   empty row that would be a row to click and fail on. */
static int dat_conn_valid(const dat_connrec* r) {
    return r->type == DAT_CONNT_TSQL ? r->server[0] != 0 : r->file[0] != 0;
}

/* Add the record the lines so far described. `typed` says a type= line was seen;
   without one, a record naming a server is a server - a safe guess (a file record
   has file= and nothing else), and the alternative is dropping a hand-written
   entry the person now types again. */
static int dat_conn_flush(dat_connl* out, const dat_connrec* cur, int typed,
                           char* why, int whySz) {
    dat_connrec r = *cur;
    if (!typed && r.type == DAT_CONNT_SQLITE && !r.file[0] && r.server[0])
        r.type = DAT_CONNT_TSQL;
    if (!dat_conn_valid(&r)) return 0;
    if (out->n >= NG_CONN_MAX) {
        if (why && !why[0])
            snprintf(why, (size_t)whySz, "the file holds more than %d connections; the rest were ignored",
                     NG_CONN_MAX);
        return -1;
    }
    out->r[out->n++] = r;
    return 0;
}

/* One reason per read: the first thing not understood is the one worth printing -
   fixing it is next, and a panel full of complaints is a panel nobody reads. */
static void dat_conn_say(char* why, int whySz, const char* fmt, int line, const char* what) {
    if (!why || why[0]) return;
    snprintf(why, (size_t)whySz, fmt, line, what);
}

void dat_conn_label(const dat_connrec* r, char* out, int n) {
    if (r->type == DAT_CONNT_SQLITE) { snprintf(out, (size_t)n, "%s", r->file); return; }
    if (r->database[0])
        snprintf(out, (size_t)n, "%s \xc2\xb7 %s", r->server, r->database);
    else
        snprintf(out, (size_t)n, "%s", r->server);
}


int dat_conn_same(const dat_connrec* a, const dat_connrec* b) {
    if (a->type != b->type) return 0;
    if (a->type == DAT_CONNT_SQLITE) return !strcmp(a->file, b->file);
    return a->port == b->port && !strcmp(a->server, b->server)
        && !strcmp(a->database, b->database);
}


int dat_conn_serialize(const dat_connl* l, char* out, int cap) {
    if (!l || cap <= 0) return -1;
    int n = 0;
    /* DAT_CONN_KEYS is the count of lines a record can emit ([connection] + type +
       at most four fields). The bound is checked, not trusted: a short buffer makes
       the write refuse and the old file stay. */
    /* The estimate is exact: the fixed header, then each record's fixed lines at
       their longest possible spelling plus the full length of every string field
       it can emit. An under-sized estimate would let the writes below reach the
       end of the buffer before the bound is checked. */
    const char* head =
                  "# SQLon connections, most recent first.\n"
                  "# type=sqlite needs file=; type=sqlserver needs server= and may have\n"
                  "# auth=, user=, database=, port= and encrypt=off|request|require.\n"
                  "# No password is kept in this file.\n";
    int need = (int)strlen(head);
    for (int i = 0; i < l->n; i++) {
        const dat_connrec* r = &l->r[i];
        need += 20 + (r->type == DAT_CONNT_SQLITE ? 6 : 9);    /* \n[connection]\ntype=<t>\n */
        if (r->type == DAT_CONNT_SQLITE) {
            need += 6 + (int)strlen(r->file);                  /* file=<file>\n */
        } else {
            need += 21 + (int)strlen(r->server);               /* server=<server>\nauth=<auth>\n */
            if (r->port)            need += 17;                /* port=<int>\n, INT_MAX spelled out */
            if (r->encrypt != NG_ENC_REQUEST)
                need += 9 + (int)strlen(ng_encName[r->encrypt]);   /* encrypt=<name>\n */
            if (r->user[0])         need += 6 + (int)strlen(r->user);
            if (r->database[0])     need += 10 + (int)strlen(r->database);
        }
    }
    if (need > cap) return -1;

    n += snprintf(out + n, (size_t)(cap - n), "%s", head);
    if (n >= cap) return -1;      /* snprintf stopped early: the text is truncated */
    for (int i = 0; i < l->n; i++) {
        const dat_connrec* r = &l->r[i];
        n += snprintf(out + n, (size_t)(cap - n), "\n[connection]\ntype=%s\n",
                      r->type == DAT_CONNT_TSQL ? "sqlserver" : "sqlite");
        if (n >= cap) return -1;  /* every write checks the bound: a truncated line
                                     must not be followed by a write past the end */
        if (r->type == DAT_CONNT_SQLITE) {
            n += snprintf(out + n, (size_t)(cap - n), "file=%s\n", r->file);
            if (n >= cap) return -1;
        } else {
            n += snprintf(out + n, (size_t)(cap - n), "server=%s\nauth=%s\n",
                          r->server, r->auth == DAT_CONNA_WIN ? "windows" : "sql");
            if (n >= cap) return -1;
            /* Only non-default ports and non-default encryption levels are written:
               a file of lines that all say the default stops exceptions standing out. */
            if (r->port) {
                n += snprintf(out + n, (size_t)(cap - n), "port=%d\n", r->port);
                if (n >= cap) return -1;
            }
            if (r->encrypt != NG_ENC_REQUEST) {
                n += snprintf(out + n, (size_t)(cap - n), "encrypt=%s\n", ng_encName[r->encrypt]);
                if (n >= cap) return -1;
            }
            if (r->user[0]) {
                n += snprintf(out + n, (size_t)(cap - n), "user=%s\n", r->user);
                if (n >= cap) return -1;
            }
            if (r->database[0]) {
                n += snprintf(out + n, (size_t)(cap - n), "database=%s\n", r->database);
                if (n >= cap) return -1;
            }
        }
    }
    return n;
}


int dat_conn_parse(const char* text, dat_connl* out,
                                             char* why, int whySz) {
    if (why) why[0] = 0;
    out->n = 0;
    if (!text) return 0;

    int rc = 0;
    dat_connrec cur;
    int have = 0;        /* a [connection] header has been seen                 */
    int typed = 0;       /* this record said sqlite or sqlserver                */
    int drop = 0;        /* this record holds a value too long for its buffer   */
    int line = 0;

    memset(&cur, 0, sizeof cur);
    /* A file written before encryption existed has no level key; reading its absence
       as "off" would quietly downgrade every earlier connection. Absence means "nothing
       was said" - the level the library uses when nothing is said. */
    cur.encrypt = NG_ENC_REQUEST;
    const char* p = text;
    while (*p) {
        const char* e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        line++;
        char ln[NG_PATH_MAX + NG_NAME_MAX * 3 + 16];
        if (len >= (int)sizeof ln) {          /* a line this long is not a key=value */
            rc = -1;
            if (why && !why[0])
                snprintf(why, (size_t)whySz, "line %d is longer than this program can read; it was skipped", line);
            p = e ? e + 1 : p + strlen(p);
            continue;
        }
        memcpy(ln, p, (size_t)len);
        ln[len] = 0;
        p = e ? e + 1 : p + strlen(p);
        if (len && ln[len - 1] == '\r') ln[--len] = 0;   /* written on Windows, read here */

        char* s = ln;
        while (*s == ' ' || *s == '\t') s++;
        char* t = s + strlen(s);
        while (t > s && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;
        if (!*s || *s == '#' || *s == ';') continue;

        if (!strncmp(s, "[connection]", 12)) {
            if (have && !drop && dat_conn_flush(out, &cur, typed, why, whySz) < 0) { rc = -1; break; }
            memset(&cur, 0, sizeof cur);
            cur.encrypt = NG_ENC_REQUEST;
            have = 1; typed = 0; drop = 0;
            continue;
        }

        char* eq = strchr(s, '=');
        if (!eq) {
            rc = -1;
            dat_conn_say(why, whySz, "line %d is not a %s pair; it was skipped", line, "key=value");
            continue;
        }
        *eq = 0;
        const char* key = s;
        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;         /* never written by the program;
                                                              a hand-edited path means the path */
        t = val + strlen(val);
        while (t > val && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;
        if (!have) {
            rc = -1;
            dat_conn_say(why, whySz, "line %d names %s before any [connection]; it was skipped", line, key);
            continue;
        }

        if (!strcmp(key, "type")) {
            if      (!strcmp(val, "sqlserver")) { cur.type = DAT_CONNT_TSQL;  typed = 1; }
            else if (!strcmp(val, "sqlite"))    { cur.type = DAT_CONNT_SQLITE; typed = 1; }
            else { rc = -1; drop = 1;
                   dat_conn_say(why, whySz, "line %d has an unknown connection %s; that entry was skipped", line, "type"); }
        } else if (!strcmp(key, "auth")) {
            cur.auth = !strcmp(val, "windows") ? DAT_CONNA_WIN : DAT_CONNA_SQL;
        } else if (!strcmp(key, "port")) {
            /* A port that is not a number, or outside range, is not silently turned into
               a default: connecting somewhere else is a quieter failure than saying the
               line made no sense. */
            char* end = 0;
            long pv = strtol(val, &end, 10);
            if (end == val || *end || pv < 0 || pv > 65535) {
                rc = -1; drop = 1;
                dat_conn_say(why, whySz, "line %d has a %s that is not a port; that entry was skipped", line, "port");
            } else cur.port = (int)pv;
        } else if (!strcmp(key, "encrypt")) {
            if      (!strcmp(val, "off"))     cur.encrypt = NG_ENC_OFF;
            else if (!strcmp(val, "request")) cur.encrypt = NG_ENC_REQUEST;
            else if (!strcmp(val, "require")) cur.encrypt = NG_ENC_REQUIRE;
            else { rc = -1; drop = 1;
                   dat_conn_say(why, whySz, "line %d has an unknown encryption %s; that entry was skipped", line, "level"); }
            /* `strict` lands in that refusal on purpose: a level this program will not
               ask for, named as such rather than treated as a typo. */
        } else if (!strcmp(key, "password") || !strcmp(key, "pwd")) {
            /* Not read, and said out loud: a file that promises no secret should not
               quietly keep one it was handed. The record itself stays - the password
               belongs to the session that types it. */
            rc = -1;
            dat_conn_say(why, whySz, "line %d has a %s; this program does not read those", line, "password");
        } else if (!strcmp(key, "file")) {
            if ((int)strlen(val) >= (int)sizeof cur.file) {
                rc = -1; drop = 1;
                dat_conn_say(why, whySz, "line %d has a %s too long to hold; that entry was skipped", line, "file path");
            } else snprintf(cur.file, sizeof cur.file, "%s", val);
        } else {
            char* dst  = !strcmp(key, "server")   ? cur.server
                       : !strcmp(key, "database") ? cur.database
                       : !strcmp(key, "user")     ? cur.user : NULL;
            int   dsz  = !strcmp(key, "server")   ? (int)sizeof cur.server
                       : !strcmp(key, "database") ? (int)sizeof cur.database
                       : !strcmp(key, "user")     ? (int)sizeof cur.user : 0;
            if (!dst) continue;                  /* a key from a later version */
            if ((int)strlen(val) >= dsz) {
                rc = -1; drop = 1;
                dat_conn_say(why, whySz, "line %d has a %s too long to hold; that entry was skipped", line, key);
            } else snprintf(dst, (size_t)dsz, "%s", val);
        }
    }

    if (have && !drop && dat_conn_flush(out, &cur, typed, why, whySz) < 0) rc = -1;
    return rc;
}


void dat_conn_remember(dat_connl* l, dat_connrec r, int* dropped) {
    if (dropped) *dropped = 0;
    int at = -1;
    for (int i = 0; i < l->n; i++) if (dat_conn_same(&l->r[i], &r)) { at = i; break; }
    if (at > 0) {
        dat_connrec hold = l->r[at];
        for (int i = at; i > 0; i--) l->r[i] = l->r[i - 1];
        l->r[0] = hold;
        return;
    }
    if (at == 0) return;
    if (l->n < NG_CONN_MAX) { l->n++; }
    else {
        *dropped = 1;
        for (int i = l->n - 1; i > 0; i--) l->r[i] = l->r[i - 1];
        l->r[0] = r;
        return;
    }
    for (int i = l->n - 1; i > 0; i--) l->r[i] = l->r[i - 1];
    l->r[0] = r;
}


void dat_conn_forget(dat_connl* l, int i) {
    if (i < 0 || i >= l->n || l->n > NG_CONN_MAX) return;
    for (int j = i; j + 1 < l->n && j + 1 < NG_CONN_MAX; j++) l->r[j] = l->r[j + 1];
    l->n--;
}


int dat_conn_load(const char* path, dat_connl* out,
                                            char* text, int textCap,
                                            char* why, int whySz) {
    out->n = 0;
    if (why) why[0] = 0;
    if (!path || !path[0]) return -1;
    int used = 0;
    int rr = dat_file_read(path, text, textCap, &used);
    if (rr == 1) return 2;                       /* no such file */
    if (rr) return -1;                           /* there, but unreadable */
    if (used >= textCap - 1) {
        if (why) snprintf(why, (size_t)whySz,
                          "the connection file is bigger than this program reads (%d bytes); the end was not read",
                          textCap);
        /* fall through: what was read is still parsed */
    }
    int rc = dat_conn_parse(text, out, why, whySz);
    return rc ? 1 : 0;
}


int dat_conn_save(const char* path, const dat_connl* l,
                                            char* text, int textCap,
                                            char* why, int whySz) {
    if (why) why[0] = 0;
    if (!path || !path[0]) { if (why) snprintf(why, (size_t)whySz, "no place to keep connections was found"); return -1; }
    int n = dat_conn_serialize(l, text, textCap);
    if (n < 0) {
        if (why) snprintf(why, (size_t)whySz, "the connection list does not fit in %d bytes", textCap);
        return -1;
    }
    char dir[NG_PATH_MAX];
    dat_path_dir(path, dir, sizeof dir);
    if (dir[0] && dat_dir_make(dir) != 0) {
        if (why) snprintf(why, (size_t)whySz, "the folder for connections could not be created: %s", dir);
        return -1;
    }
    if (dat_file_write(path, text, (size_t)n) != 0) {
        if (why) snprintf(why, (size_t)whySz, "%s could not be written", path);
        return -1;
    }
    return 0;
}



#endif /* DAT_CONN_IMPL_DONE */
#endif /* DAT_CONN_IMPL */

#endif /* DAT_CONN_H */
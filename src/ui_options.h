/* SQLon - ui_options.h
   the Options dialog's record: theme, default script case, animated
   transitions. One file, options.ini, in the config directory the connection
   list and the window record already answer to (dat_config_file - SQLO_CONFIG_DIR
   first); one key per setting, each written as the word the dialog shows it
   with, so the file reads as the dialog does. Read on startup before the view
   model is built - the palette and the transition switch are decided before
   the first node is seeded - and written when the dialog's OK commits.
   A missing, unreadable or half-written file is silent: the defaults answer
   for it, the way a first run's window.ini does. */
#ifndef UI_OPTIONS_H
#define UI_OPTIONS_H

/* The three settings' values. Dark and on are the defaults and the values the
   screenshot session holds; the dialog's seg controls index these in order. */
enum { OPT_THEME_DARK = 0, OPT_THEME_LIGHT, OPT_N_THEME };
enum { OPT_ANIM_ON = 0, OPT_ANIM_OFF, OPT_N_ANIM };
enum { OPT_CASE_LOWER = 0, OPT_CASE_UPPER, OPT_CASE_PASCAL, OPT_CASE_CAMEL, OPT_N_CASE };

typedef struct {
    int theme;      /* OPT_THEME_*  */
    int scase;      /* OPT_CASE_*   */
    int anim;       /* OPT_ANIM_*   */
} ui_optrec;

/* The defaults: the dark theme, uppercase keywords (what the generated scripts
   have always been), transitions on. */
NG_MAYBE_UNUSED static void ui_opt_defaults(ui_optrec* r) {
    r->theme = OPT_THEME_DARK;
    r->scase = SQL_CASE_UPPER;
    r->anim  = OPT_ANIM_ON;
}

/* The words the dialog shows, in the order the seg controls index them. The
   file stores the same words, so what was chosen can be read back - and read
   by a person - without the dialog in front of it. */
static const char* const ui_opt_themeName[OPT_N_THEME] = { "Dark", "Light" };
static const char* const ui_opt_caseName[OPT_N_CASE]  = { "Lowercase", "UPPERCASE",
                                                          "PascalCase", "camelCase" };
static const char* const ui_opt_animName[OPT_N_ANIM]  = { "On", "Off" };

/* The three controls by index - the names the seg widgets label their cells
   with and the counts they divide the track by, one place for both readers. */
NG_MAYBE_UNUSED static const char* const* ui_opt_names(int g) {
    return g == 0 ? ui_opt_themeName : (g == 1) ? ui_opt_caseName : ui_opt_animName;
}
NG_MAYBE_UNUSED static int ui_opt_count(int g) {
    return g == 0 ? OPT_N_THEME : (g == 1) ? OPT_N_CASE : OPT_N_ANIM;
}

/* The file's whole text: a header comment, then the three keys. */
NG_MAYBE_UNUSED static int ui_opt_serialize(const ui_optrec* r, char* out, int cap) {
    if (!r || cap <= 0) return -1;
    const char* head =
                  "# SQLon options: the theme, the default script case and whether\n"
                  "# reveals animate. Written when the Options dialog's OK commits;\n"
                  "# read back on startup. A missing or unreadable file is normal (a\n"
                  "# first run has none) and is ignored: the defaults answer for it.\n";
    int need = (int)strlen(head) + 96;          /* the three keys, worst case */
    if (need > cap) return -1;
    int n = snprintf(out, (size_t)cap, "%s\n[options]\n", head);
    if (n < 0 || n >= cap) return -1;
    n += snprintf(out + n, (size_t)(cap - n), "theme=%s\nscriptcase=%s\nanim=%s\n",
                  ui_opt_themeName[r->theme], ui_opt_caseName[r->scase],
                  ui_opt_animName[r->anim]);
    if (n < 0 || n >= cap) return -1;
    return n;
}

/* The file, read into the record. 0 = understood, 1 = not fully (the reason is
   given; the keys that did parse are still in the record), 2 = nothing to read.
   A key from a later version is skipped, the way the connection parser skips
   one; a value that is not one of the setting's words, or a keyless line, is
   silent: the default answers for it, and no host says the reason out loud. */
NG_MAYBE_UNUSED static int ui_opt_parse(const char* text, ui_optrec* r,
                                        char* why, int whySz) {
    if (why) why[0] = 0;
    ui_opt_defaults(r);
    if (!text || !text[0]) return 2;

    int rc = 0, line = 0;
    const char* p = text;
    while (*p) {
        const char* e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        line++;
        char ln[128];
        if (len >= (int)sizeof ln) {
            rc = 1;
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
        /* the one section header this file has; any other header is a keyless
           line and falls to the refusal below, like every other malformed line */
        if (!strncmp(s, "[options]", 9)) continue;

        char* eq = strchr(s, '=');
        if (!eq) {
            rc = 1;
            if (why && !why[0])
                snprintf(why, (size_t)whySz, "line %d is not a %s pair; it was skipped", line, "key=value");
            continue;
        }
        *eq = 0;
        const char* key = s;
        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        t = val + strlen(val);
        while (t > val && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;

        int hit = 0;
        if (!strcmp(key, "theme")) {
            for (int i = 0; i < OPT_N_THEME; i++) if (!strcmp(val, ui_opt_themeName[i])) { r->theme = i; hit = 1; break; }
            if (!hit) { rc = 1; if (why && !why[0]) snprintf(why, (size_t)whySz, "line %d: theme is not one of the dialog's words; the default answers", line); }
        } else if (!strcmp(key, "scriptcase")) {
            for (int i = 0; i < OPT_N_CASE; i++) if (!strcmp(val, ui_opt_caseName[i])) { r->scase = i; hit = 1; break; }
            if (!hit) { rc = 1; if (why && !why[0]) snprintf(why, (size_t)whySz, "line %d: scriptcase is not one of the dialog's words; the default answers", line); }
        } else if (!strcmp(key, "anim")) {
            for (int i = 0; i < OPT_N_ANIM; i++) if (!strcmp(val, ui_opt_animName[i])) { r->anim = i; hit = 1; break; }
            if (!hit) { rc = 1; if (why && !why[0]) snprintf(why, (size_t)whySz, "line %d: anim is not one of the dialog's words; the default answers", line); }
        }
        /* any other key is from a later version: skipped, not refused */
    }
    return rc;
}

/* The file, read. A missing file is not a failure (a first run has none):
   0 = understood, 1 = not (reason given), 2 = no file, -1 = unreadable -
   the four answers ui_win_load gives, given the same way. */
NG_MAYBE_UNUSED static int ui_opt_load(const char* path, ui_optrec* out,
                                       char* why, int whySz) {
    if (why) why[0] = 0;
    if (!path || !path[0]) return -1;
    char text[512];
    int used = 0;
    int rr = dat_file_read(path, text, (int)sizeof text, &used);
    if (rr == 1) { ui_opt_defaults(out); return 2; }
    if (rr) { ui_opt_defaults(out); return -1; }
    return ui_opt_parse(text, out, why, whySz);
}

/* The file, written in one piece through a temporary name and a rename: the
   next start never reads half of one. The directory is made first so it
   appears on a first run without anyone creating anything. A refusal leaves
   the previous file alone. */
NG_MAYBE_UNUSED static int ui_opt_save(const char* path, const ui_optrec* r,
                                       char* text, int textCap,
                                       char* why, int whySz) {
    if (why) why[0] = 0;
    if (!path || !path[0]) { if (why) snprintf(why, (size_t)whySz, "no place to keep the options was found"); return -1; }
    int n = ui_opt_serialize(r, text, textCap);
    if (n < 0) {
        if (why) snprintf(why, (size_t)whySz, "the options record does not fit in %d bytes", textCap);
        return -1;
    }
    char dir[NG_PATH_MAX];
    dat_path_dir(path, dir, sizeof dir);
    if (dir[0] && dat_dir_make(dir) != 0) {
        if (why) snprintf(why, (size_t)whySz, "the folder for the options could not be created: %s", dir);
        return -1;
    }
    if (dat_file_replace(path, text, (size_t)n) != 0) {
        if (why) snprintf(why, (size_t)whySz, "the options could not be written to %s", path);
        return -1;
    }
    return 0;
}

/* The one options.ini in the config directory, the same folder window.ini
   answers to. */
NG_MAYBE_UNUSED static void ui_opt_path(char* buf, int cap) {
    dat_config_file(buf, cap, "options.ini");
}

#endif /* UI_OPTIONS_H */
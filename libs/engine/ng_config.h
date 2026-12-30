/*
  ng_config.h : ALL tunable constants, colors and layout metrics of SQLon.
  Part of SQLon - a modern SQL editor in the spirit of SQL Server Management Studio.

  License: zlib/libpng (see LICENSE). (c) 2026 André Barata.
*/
#ifndef NG_CONFIG_H
#define NG_CONFIG_H

/* ------------------------------------------------------------------ app --- */
#define NG_APP_NAME          "SQLon"

/* ------------------------------------------------------------- windowing --- */
#define NG_DEFAULT_W         1280
#define NG_DEFAULT_H         800
#define NG_MIN_W             640
#define NG_MIN_H             400
#define NG_TITLEBAR_H        30
#define NG_WINDOWBUTTON_W    46

/* Header-only modules define helpers as static; this keeps -Wunused-function quiet
   in translation units that do not use every helper. */
/* one toolchain builds this program (gcc); clang defines __GNUC__ as well, so
   there is no second case to name. */
#if defined(__GNUC__)
#define NG_MAYBE_UNUSED __attribute__((unused))
#else
#define NG_MAYBE_UNUSED
#endif

/* platform clock: implemented by the platform translation unit (main_*.c) */
double ng_now_ms(void);
double ng_real_ms(void);
void   ng_set_clock(double (*fn)(void));   /* install a virtual clock (tests) */

/* ------------------------------------------------------------- dialects ---- */
#define NG_DIALECT_SQLITE    0
#define NG_DIALECT_TSQL      1

/* --------------------------------------------------------------- OpenGL ---- */
#define NG_GL_VERSION_MAJOR  3
#define NG_GL_VERSION_MINOR  3

/* --------------------------------------------------------- render / anim --- */
#define NG_MAX_QUADS         8192          /* geometry batch capacity (quads) */
#define NG_CARET_BLINK_HZ    1.2           /* caret blinks per second */
#define NG_CARET_HOLD_MS     600.0         /* stays solid this long after something moved
                                            it (a key, a click, a drag, a form filled from
                                            a saved connection): a caret that winks out
                                            mid-typing reads as a program that lost the plot */
#define NG_DBLCLICK_MS     450            /* two releases this close = double click */
#define NG_FRAME_MS          16.666       /* headless harness step (60 fps) */

/* ----------------------------------------------------------------- fonts --- */
#define NG_FONT_UI           0             /* font slot: Open Sans (UI) */
#define NG_FONT_MONO         1             /* font slot: JetBrains Mono (editor) */
#define NG_ATLAS_WIDTH       2048          /* glyph pack bitmap width (samples) */
#define NG_ATLAS_HEIGHT      1024          /* glyph pack bitmap height (rows) */
#define NG_ATLAS_SAMPLES     3             /* horizontal oversampling: RGB subpixel phases */
#define NG_GAMMA             1.8           /* gamma */
/* The light table's exponent blends from the dark one's toward the mirror's:
   e_light = 1/NG_GAMMA + NG_GAMMA_LIGHT_MIX * (NG_GAMMA - 1/NG_GAMMA). The dark
   table lifts coverage with pow(i, 1/NG_GAMMA) (concave - glyph edges fatten on
   the dark paper); the full mirror (MIX = 1, pow(i, NG_GAMMA), convex - the halo
   trimmed on paper) read too thin, so the operator asked for half of that effect:
   NG_GAMMA_LIGHT_MIX is the one-line tunable (MIX = 0 is the dark curve on light
   paper, MIX = 1 the full mirror). NG_GAMMA_LIGHT is that blend written the way
   the atlas bakes it - text_gamma_build takes pow(i, 1/gamma), so the runtime
   gamma is the reciprocal of the exponent. The atlas bakes with the LIVE
   scheme's curve (th_gamma()) at init and re-bakes on a theme switch
   (ng_text_set_gamma) - never per frame - so the dark digest is untouched while
   the light theme gets its own falloff. */
#define NG_GAMMA_LIGHT_MIX   0.50
#define NG_GAMMA_LIGHT       (1.0 / ((1.0 / NG_GAMMA) + NG_GAMMA_LIGHT_MIX * (NG_GAMMA - 1.0 / NG_GAMMA)))

/* Which way the sub-samples map onto the colour channels of a pixel. The atlas keeps
   one horizontal sub-sample per channel: R = left third of the pixel, G = middle,
   B = right third, which is what an RGB-ordered matrix shows. On a BGR-ordered panel
   the assignment must be reversed, or the sub-pixel placement lands mirrored and the
   coloured fringes sit on the wrong side of every stem. Compile -DNG_SUBPIX_BGR=1. */
#ifndef NG_SUBPIX_BGR
#define NG_SUBPIX_BGR        0
#endif

/* Sizes are true ems (same physical size in any face): stb's pack API is fed a
   negative size, which maps 1 em to that many pixels. */
#define NG_UI_SIZES          { 10, 11, 12, 13, 14, 16, 18, 22 }
#define NG_UI_NSIZES         8
#define NG_MONO_SIZES        { 12, 14, 16, 18, 20, 24 }
#define NG_MONO_NSIZES       6

#define NG_UI_FONT_SIZE      13
/* The dialog question, at 18 not 13: a modal's title is the one line worth reading
   from across the room. 18 and not 19.5 because 18 is a size the font is really
   baked at - asking for 19, the text layer quietly draws 18, so the number in the
   source would lie. The baked-size list above is the only place the truth is. */
#define NG_UI_FONT_TITLE     18
#define NG_EDITOR_FONT_SIZE  16
#define NG_GRID_FONT_SIZE    14

/* --------------------------------------------------------------- layout ---- */
#define NG_EXPLORER_W        260           /* default object explorer width */
#define NG_TABBAR_H          30
#define NG_TOOLBAR_H         34
#define NG_MENUBAR_H         24
#define NG_STATUSBAR_H       24
#define NG_LINEHEIGHT_PAD    1             /* extra px between editor rows */
#define NG_GUTTER_PAD        12            /* line-number gutter padding       */
#define NG_FOLD_W            12            /* fold (+/-) marker width in the gutter */
#define NG_GUTTER_FONT_SIZE  11            /* line number size                 */
#define NG_CARET_W           2            /* editor caret width (px)          */
#define NG_TREE_ROW_H        22
#define NG_MENU_ITEM_H       26
#define NG_SPLITTER_W        6
#define NG_ICON_SIZE         16            /* an icon's size on screen, in logical px */
#define NG_TITLE_ICON_SZ     24            /* the titlebar's app icon, in logical px: the
                                                mark composited in full colour at its drawn
                                                size (res/logo24.png / logo48.png), not a
                                                cell of the 16 px sheet - see ng_logo_load */
#define NG_ICON_SHEET_COLS   8             /* columns in res/icon16.png and icon32.png:
                                                tools/mkicons.py's COLS, which is the same
                                                at every cell size - the cell is the sheet
                                                width divided by it, not the icon size */
#define NG_TREE_INDENT       16           /* object explorer indent per level */
#define NG_EDITOR_PAD        8            /* editor text padding */
#define NG_TAB_W             160           /* default query tab width */
#define NG_TAB_STOPS       4             /* spaces per tab stop in the editor */
#define NG_MINIMAP_W         60           /* minimap width (0 disables) */
#define NG_MINIMAP_PAD       4            /* gap between the strip edge and its bars */

/* ----------------------------------------------------------------- theme --- */
/* Colors are RGBA bytes; the UI layout code references them by pointer */
typedef struct ng_color { unsigned char r, g, b, a; } ng_color;

#define NG_C(r,g,b) { (unsigned char)(r), (unsigned char)(g), (unsigned char)(b), 255 }
#define NG_CA(r,g,b,a) { (unsigned char)(r), (unsigned char)(g), (unsigned char)(b), (unsigned char)(a) }

/* The theme: two tables of colours and one live palette. The names the whole UI
   reads - th_bg, th_text, th_popup and the rest - are unchanged by the switch:
   each is a macro over the live table below, so every consumer compiles as it did
   and a theme change repaints everything that reads the names at draw time.
   Dark is the default and the one the screenshot session holds; light is the same
   layout in the day scheme. The view model's own node colours are copied at build,
   so the Options dialog's OK re-seeds them with the rebuild it runs (ui_action.h);
   everything drawn straight from these names follows the switch on its own.
   The four entries that are the same in both schemes - the status bar's blue and
   white, the window shadow and the modal scrim - stay plain constants below. */
typedef struct {
    ng_color bg, bg_dim, panel_top, panel_bot, panel, panel_hi, border, border_soft;
    ng_color text, text_dim, text_faint, text_bright;
    ng_color accent, accent_hi, logo_lid, accent_dim, accent_down;
    ng_color sel, sel_dim, caret, row_alt;
    ng_color header_top, header_bot, gridline;
    ng_color gutter, gutter_text, gutter_cur;
    ng_color tab_active, tab_idle;
    ng_color title_bg;
    ng_color err, warn, ok;
    ng_color curline, curline_dim, bracket, mm_view;
    ng_color popup;
    ng_color syn_kw, syn_type, syn_string, syn_number, syn_comment;
    ng_color syn_func, syn_var, syn_op, syn_obj;
    ng_color icon;            /* the baked sheet's ink tinted at draw time: both
                               themes' tints are their ink family's RGB at 0.8x,
                               the alpha untouched */
    int light;                /* which table this is: 0 dark, 1 light. The glyph
                               atlas reads it (th_gamma()) so a bake always
                               matches the scheme on screen; th_set_theme is the
                               only writer. */
} ng_theme;

/* dark theme, in the spirit of SSMS' dark colour scheme */
static const ng_theme th_darkT = {
    NG_C( 30,  30,  30),      /* editor / canvas */
    NG_C( 25,  25,  25),      /* the dim panel behind it */
    NG_C( 45,  45,  48),      /* chrome gradient */
    NG_C( 37,  37,  38),      /* chrome gradient, foot */
    NG_C( 40,  40,  42),      /* flat panel */
    NG_C( 52,  52,  55),      /* hover */
    NG_C( 63,  63,  70),      /* border */
    NG_CA( 63,  63,  70, 120),/* border, soft */
    NG_C(220, 220, 220),      /* text */
    NG_C(150, 150, 150),      /* text, dim */
    NG_C(110, 110, 110),      /* text, faint */
    NG_C(245, 245, 245),      /* text, bright */
    NG_C(  0, 122, 204),      /* SSMS blue */
    NG_C( 20, 145, 225),      /* accent, hot */
    NG_C( 64, 164, 224),      /* the logo's lighter lid */
    NG_C( 15,  78, 128),      /* accent, dim */
    NG_C( 15,  78, 128),      /* accent, pressed: the dim blue itself on dark */
    NG_C( 38,  79, 120),      /* selection */
    NG_C( 45,  48,  52),      /* inactive selection */
    NG_C(180, 180, 175),      /* caret */
    NG_C( 36,  36,  38),      /* alternating row */
    NG_C( 58,  58,  62),      /* grid header, top */
    NG_C( 48,  48,  52),      /* grid header, foot */
    NG_C( 56,  56,  60),      /* gridline */
    NG_C( 34,  34,  34),      /* gutter */
    NG_C(115, 115, 115),      /* gutter text */
    NG_C(190, 190, 190),      /* gutter text, current line */
    NG_C( 30,  30,  30),      /* active tab */
    NG_C( 48,  48,  51),      /* idle tab */
    NG_C( 38,  38,  40),      /* titlebar */
    NG_C(230,  20,  40),      /* error */
    NG_C(230, 160,  60),      /* lint warning: the amber a catalog's "unknown name"
                                 gets - the squiggle and its gutter mark share it */
    NG_C( 93, 197, 112),      /* ok */
    NG_CA(255, 255, 255,   9),/* active editor line */
    NG_CA(255, 255, 255,   4),/* editor line, dim */
    NG_CA(120, 190, 255,  40),/* matching bracket */
    NG_CA(255, 255, 255,  26),/* minimap viewport */
    NG_CA( 36,  36,  40, 204),/* popup glass */
    NG_C( 86, 156, 214),      /* keyword */
    NG_C( 78, 201, 176),      /* data type */
    NG_C(206, 145, 120),      /* literal */
    NG_C(181, 206, 168),      /* number */
    NG_C(106, 153,  85),      /* comment */
    NG_C(220, 220, 170),      /* builtin function */
    NG_C(156, 220, 254),      /* @variable */
    NG_C(212, 212, 212),      /* operator */
    NG_C(214, 192, 122),      /* [quoted] / schema-qualified */
    NG_CA(204, 204, 204, 235),/* the sheet's ink on the dark chrome - the white
                                 ink's RGB multiplied by 0.8, #cccccc at 235 */
    0,                        /* dark */
};

/* the light theme: the same layout in day colours - a paper background, ink text,
   the same SSMS blue for the accent, and washes of black where the dark theme
   washes white (the current line, the minimap viewport), so a light panel still
   shows what it is marking. */
static const ng_theme th_lightT = {
    NG_C(243, 243, 243),      /* paper */
    NG_C(236, 236, 236),      /* the dim panel behind it */
    NG_C(250, 250, 251),      /* chrome gradient */
    NG_C(238, 238, 240),      /* chrome gradient, foot */
    NG_C(242, 242, 244),      /* flat panel */
    NG_C(229, 229, 233),      /* hover */
    NG_C(196, 196, 202),      /* border */
    NG_CA(196, 196, 202, 120),/* border, soft */
    NG_C( 64,  64,  68),      /* ink - #404044, the softened near-black the
                                 fonts take (the sheet's icon tint used to share
                                 it; it now carries the fonts' ink a fifth darker) */
    NG_C(105, 105, 110),      /* text, dim */
    NG_C(140, 140, 145),      /* text, faint */
    NG_C( 59,  59,  61),      /* text, bright - the near-black the label surfaces
                                 take, 20% toward white: c' = c + 0.2*(255-c) */
    NG_C(  0, 122, 204),      /* the same SSMS blue */
    NG_C( 20, 145, 225),      /* accent, hot */
    NG_C( 64, 164, 224),      /* the logo's lighter lid */
    NG_C(  0,  90, 158),      /* accent, dim */
    NG_C(158, 201, 237),      /* accent, pressed: a pale sky blue, same 208 deg
                                 hue family, raised luminance, so the dark inks
                                 read on it - #404044 at 5.8:1, #0a0a0c at
                                 11:1 (the dim blue's 1.45:1 against the ink is
                                 what the operator asked to be fixed) */
    NG_C(180, 214, 247),      /* selection */
    NG_C(210, 210, 214),      /* inactive selection */
    NG_C( 40,  40,  44),      /* caret */
    NG_C(236, 236, 238),      /* alternating row */
    NG_C(232, 232, 236),      /* grid header, top */
    NG_C(222, 222, 227),      /* grid header, foot */
    NG_C(214, 214, 219),      /* gridline */
    NG_C(235, 235, 237),      /* gutter */
    NG_C(120, 120, 125),      /* gutter text */
    NG_C( 60,  60,  64),      /* gutter text, current line */
    NG_C(243, 243, 243),      /* active tab */
    NG_C(222, 222, 227),      /* idle tab */
    NG_C(242, 242, 244),      /* titlebar - the flat panel's tone, NOT a tone of
                                 its own: the strip wears the menu titles' hover
                                 wash (panel_hi, 229) over it, and a resting tone
                                 closer to the wash than the panel is leaves the
                                 hover no headroom - at 233 the wash sat 4 levels
                                 away and the light theme's menu hover read as no
                                 hover at all (the operator's report), while the
                                 dark strip (38) keeps 14 levels under its wash
                                 (52). The panel tone keeps the same 13-14 level
                                 step the dark scheme spends. */
    NG_C(200,  20,  40),      /* error */
    NG_C(190, 130,  20),      /* lint warning */
    NG_C( 40, 150,  70),      /* ok */
    NG_CA(  0,   0,   0,  9), /* active editor line: a wash of black where the
                                 dark theme washes white */
    NG_CA(  0,   0,   0,  4), /* editor line, dim */
    NG_CA(  0, 122, 204, 50), /* matching bracket */
    NG_CA(  0,   0,   0, 20), /* minimap viewport */
    NG_CA(240, 240, 243, 214),/* popup glass */
    NG_C(  0,  70, 160),      /* keyword */
    NG_C(103, 109, 107),      /* data type - #676d6b, the type-name ink the
                                 operator asked for in place of the old green */
    NG_C(163,  90,  50),      /* literal */
    NG_C( 95, 135,  60),      /* number */
    NG_C( 60, 120,  50),      /* comment */
    NG_C(140, 130,  30),      /* builtin function */
    NG_C(  0, 140, 190),      /* @variable */
    NG_C( 70,  70,  74),      /* operator */
    NG_C(150, 120,  40),      /* [quoted] / schema-qualified */
    NG_C( 51,  51,  54),      /* the sheet's ink on the light chrome - #333336,
                                 the fonts' ink #404044 with its RGB multiplied
                                 by 0.8 */
    1,                        /* light */
};

/* The live palette: ONE symbol shared by every translation unit. The widget
   archives (libs/ui, libs/engine) paint from it and the application switches it
   at runtime, so a per-TU copy would let the two disagree - the toolbar's
   database combo, painted out of libui.a, would keep the dark scheme after the
   application went light. Defined once in the engine archive (the test stub
   carries the same copy); the dark table until the Options dialog calls
   th_set_theme to say otherwise. */
extern ng_theme th_pal;

/* The names consumers read, unchanged: one macro per entry of the live table. */
#define th_bg (th_pal.bg)
#define th_bg_dim (th_pal.bg_dim)
#define th_panel_top (th_pal.panel_top)
#define th_panel_bot (th_pal.panel_bot)
#define th_panel (th_pal.panel)
#define th_panel_hi (th_pal.panel_hi)
#define th_border (th_pal.border)
#define th_border_soft (th_pal.border_soft)
#define th_text (th_pal.text)
#define th_text_dim (th_pal.text_dim)
#define th_text_faint (th_pal.text_faint)
#define th_text_bright (th_pal.text_bright)
#define th_accent (th_pal.accent)
#define th_accent_hi (th_pal.accent_hi)
#define th_logo_lid (th_pal.logo_lid)
#define th_accent_dim (th_pal.accent_dim)
#define th_accent_down (th_pal.accent_down)
#define th_sel (th_pal.sel)
#define th_sel_dim (th_pal.sel_dim)
#define th_caret (th_pal.caret)
#define th_row_alt (th_pal.row_alt)
#define th_header_top (th_pal.header_top)
#define th_header_bot (th_pal.header_bot)
#define th_gridline (th_pal.gridline)
#define th_gutter (th_pal.gutter)
#define th_gutter_text (th_pal.gutter_text)
#define th_gutter_cur (th_pal.gutter_cur)
#define th_tab_active (th_pal.tab_active)
#define th_tab_idle (th_pal.tab_idle)
#define th_title_bg (th_pal.title_bg)
#define th_err (th_pal.err)
#define th_warn (th_pal.warn)
#define th_ok (th_pal.ok)
#define th_curline (th_pal.curline)
#define th_curline_dim (th_pal.curline_dim)
#define th_bracket (th_pal.bracket)
/* The rectangle in the minimap that says which part of the file is on screen. It
   is a window drawn over a picture, not a selection, so it is a wash of white
   with a border rather than another blue. */
#define th_mm_view (th_pal.mm_view)
#define th_popup (th_pal.popup)
#define th_syn_kw (th_pal.syn_kw)
#define th_syn_type (th_pal.syn_type)
#define th_syn_string (th_pal.syn_string)
#define th_syn_number (th_pal.syn_number)
#define th_syn_comment (th_pal.syn_comment)
#define th_syn_func (th_pal.syn_func)
#define th_syn_var (th_pal.syn_var)
#define th_syn_op (th_pal.syn_op)
#define th_syn_obj (th_pal.syn_obj)
#define th_icon (th_pal.icon)

/* The status bar keeps one blue and one white in both schemes: it is the
   program's own bar, not the window's chrome, and the schemes do not reach it.
   Same for the window shadow and the modal scrim below - all four stay plain
   constants while the palette above switches. */
static const ng_color th_status_bg   = NG_C(  0, 105, 175);
static const ng_color th_status_text = NG_C(240, 240, 240);
static const ng_color th_shadow      = NG_CA(  0,   0,   0, 110);

/* behind a modal dialog only: the dialog dims the window without burying it.
   This one constant is the dialog's whole scrim - there is no second copy of
   the number anywhere. */
static const ng_color th_scrim       = NG_CA(  0,   0,   0,  98);

/* Frost popup surfaces (ui_skin_popup in libs/ui/ui_skin.h): menus, lists and
   dialogs are dark and slightly translucent - the window reads through them -
   and seat on the window with a twelve-step shadow. The halo is SYMMETRIC:
   each step i is the panel rect grown by i px on every side with radius + i,
   1 px per step, so the band is twelve px wide. The step alphas run 9 down to
   3, calibrated so the pixel next to the border sits ~8 below the background
   on dark themes and the ramp fades to nothing at the band edge; the overlap
   of the twelve reads as a soft edge without a blur primitive - there is no
   blur primitive and none is wanted, the GL and DX11 backends must draw the
   same bytes.

   On a frost surface the fill's own RGB is the shader's milky lift of the
   blurred scene and its alpha is the only weight it carries, so a higher
   alpha is a visibly lighter glass; 204 (20% transparency) keeps the panel
   dark enough to carry bright text over any surface the app paints. The fill
   (36,36,40) and the milky gray the lift mixes toward (142,143,146) are
   pinned here and in both shader twins. The round shader's frost path
   (uFrost) fills the surface with the CPU-blurred scene snapshot lifted
   toward the milky scatter white, and draws the border ring as a solid
   contour at its full alpha, so the surface reads as glass with a crisp edge
   rather than a flat translucent sheet.
   The light scheme fills the frost with a light glass (th_popup) instead of the
   dark fill above; the milky lift itself stays pinned in both shader twins for
   both schemes. */

/* Apply a theme: 0 dark (the default), 1 light. The Options dialog calls it on
   load and again on its OK; nothing else in the program changes the palette.
   The glyph atlas follows a flip through the app-level trigger (ui_theme_flip,
   src/ui_misc.h): the palette is colours only, the atlas bake is the text
   module's business, and the two call sites both go through that one helper. */
NG_MAYBE_UNUSED static void th_set_theme(int light) {
    th_pal = light ? th_lightT : th_darkT;
}

/* The glyph atlas's curve for the LIVE scheme: NG_GAMMA for dark (pow(i, 1/NG_GAMMA),
   NG_GAMMA_LIGHT for light (the dark exponent
   blended NG_GAMMA_LIGHT_MIX of the way toward the mirror's). ng_text_init reads
   this, so a bake - at startup, at a DPI rescale, or on a theme switch - always
   matches the scheme on screen. */
NG_MAYBE_UNUSED static double th_gamma(void) {
    return th_pal.light ? NG_GAMMA_LIGHT : NG_GAMMA;
}
static const ng_color th_popup_shadow         = NG_CA(  0,   0,   0,  9); /* step 1, next to the border - 3x contrast on a 12px band */
static const ng_color th_popup_shadow_2       = NG_CA(  0,   0,   0,  9);
static const ng_color th_popup_shadow_3       = NG_CA(  0,   0,   0,  9);
static const ng_color th_popup_shadow_4       = NG_CA(  0,   0,   0,  8);
static const ng_color th_popup_shadow_5       = NG_CA(  0,   0,   0,  8);
static const ng_color th_popup_shadow_6       = NG_CA(  0,   0,   0,  7);
static const ng_color th_popup_shadow_7       = NG_CA(  0,   0,   0,  7);
static const ng_color th_popup_shadow_8       = NG_CA(  0,   0,   0,  6);
static const ng_color th_popup_shadow_9       = NG_CA(  0,   0,   0,  5);
static const ng_color th_popup_shadow_10      = NG_CA(  0,   0,   0,  5);
static const ng_color th_popup_shadow_11      = NG_CA(  0,   0,   0,  4);
static const ng_color th_popup_shadow_12      = NG_CA(  0,   0,   0,  3); /* step 12, farthest */
/* The expand ramp's clip band: how far past a popup's rect, on every side,
   the clip reaches while the surface grows (ui_skin_expand_clip in
   libs/ui/ui_skin.h - the menu bar's dropdowns, the combobox's list, the
   context menu and its submenus all ride it). 32 px per side is a superset
   of the twelve-px shadow halo, so the ramp's clip never cuts the halo off
   on any side; the band only ever clips mid-ramp - a landed ramp is not
   clipped at all. */
#define NG_POPUP_SHADOW_BAND 32
/* The halo's width: twelve steps at 1 px each, the band ui_skin_shadow walks
   (and the clip a docked dropdown puts around it - one number, both sites). */
#define NG_POPUP_SHADOW_STEPS 12

/* linear blend of two colours (used for hover / press animation) */
static inline ng_color ng_mix_color(ng_color a, ng_color b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    ng_color o;
    o.r = (unsigned char)(a.r + (int)((float)(b.r - a.r) * t + 0.5f));
    o.g = (unsigned char)(a.g + (int)((float)(b.g - a.g) * t + 0.5f));
    o.b = (unsigned char)(a.b + (int)((float)(b.b - a.b) * t + 0.5f));
    o.a = (unsigned char)(a.a + (int)((float)(b.a - a.a) * t + 0.5f));
    return o;
}

/* Run kinds: what a codepoint of SQL text should be drawn as. The tokenizer in
   dat_sql.h produces one of these per codepoint; the text renderer looks its colour
   up in the theme. Kept here because both the language layer and the renderer
   speak it. */
typedef enum {
    RUN_PLAIN = 0, RUN_KEYWORD, RUN_TYPE, RUN_FUNCTION, RUN_STRING, RUN_NUMBER,
    RUN_COMMENT, RUN_VAR, RUN_OP, RUN_OBJECT, RUN_BAD, RUN_KINDS
} ng_run;

/* How much of the connection should be encrypted, stated here because the saved
   record (dat_conn.h), the backend (dat_db.h) and the form (ui_conn.h) must all mean
   the same thing by the same number; the words are FreeTDS' own, handed to dblib
   verbatim.

   What is NOT here matters too: `strict` asks for TDS 8.0, a protocol FreeTDS
   implements and Microsoft never did (measured: two servers answer "Cipher is
   (NONE)" under 8.0 and a real cipher under 7.4), so a strict connection speaks a
   dialect nobody answers. `request` is the default because that is what the library
   does anyway - but on a 2000 server it is satisfied by a handshake that encrypts
   nothing, which is why the *negotiated* level is read back off the server and shown. */
enum { NG_ENC_OFF = 0, NG_ENC_REQUEST = 1, NG_ENC_REQUIRE = 2 };
static const char* const ng_encName[3] = { "off", "request", "require" };


/* animation / interaction timings (seconds) */
#define NG_HOVER_FADE        0.12f         /* seconds of hover cross-fade */
#define NG_TIP_DELAY_MS      550.0         /* hover this long before a tooltip shows */
#define NG_TIP_PAD           7             /* inside padding of the tooltip box */

/* Popup expand: the menu-bar dropdowns, the combobox
   lists and the context menus grow out of the place they were opened from -
   the title's edge, the box's bottom edge, the right-click point - by a clip
   that walks down to the full rect in NG_POPUP_EXPAND_MS with an ease-out-cubic
   deceleration: quick off the mark, settling. Nothing is scaled or moved; the
   surface paints where it always paints and the clip uncovers it. Dialogs and
   tree expansion are deliberately not here: their reveals are not this ramp. */
#define NG_POPUP_EXPAND_MS   300.0         /* milliseconds of grow */

/* The ramp's state: when it started and whether it is running - fixed size,
   no allocator, so the render path stays allocation-free. Progress is
   quantized to the same 1/256 grid the hover cross-fade uses
   (ui_viewmodel.h), so a resting frame is bit-identical whatever the
   optimisation level, and the ramp lands on exactly 256/256: a settled
   surface is not clipped at all and its pixels are the pixels it always was.
   The clock is the host's (the app's virtual one in the harness): the ramp is
   a pure function of (nowMs - t0), so every run frames the same reveal. */
typedef struct {
    double t0;                        /* host-clock ms at the open that started it */
    int    active;                   /* 0 = not running: reads as landed          */
} ng_expand;

static inline void ng_expand_start(ng_expand* e, double nowMs) {
    e->t0 = nowMs; e->active = 1;
}
/* Animated transitions, the Options -> Animated transitions setting. Off makes
   every reveal land on its first frame: the popup expand ramp below reads 256 at
   once, and the hover cross-fade steps straight to its target (ui_vm_hover, in
   libs/ui/ui_viewmodel.h). The caret's blink and the tooltip's delay are not
   transitions and are not here. The app sets it from the loaded setting and
   again when the Options dialog commits; the default is on, and with it on
   nothing here changes a pixel.
   ONE symbol shared by every translation unit, the way th_pal above is: the
   widget archives read it in the ramp's progress and the hover cross-fade,
   while the application writes it at startup and on the Options commit - a
   per-TU copy would let the archives keep animating after the setting went
   off, and the desktop loop, parked on its own quiet pool, would redraw them
   only at the caret's cadence. Defined once in the engine archive; the test
   stub carries the same copy. */
extern int ng_anim_off;
NG_MAYBE_UNUSED static void ng_anim_set(int off) { ng_anim_off = (off != 0); }

/* quantized progress, 0..256: 0 before the first frame past the open, 256
   once the ramp has landed. Ease-out cubic, computed in double (IEEE-exact
   for the multiply) and quantized to the int grid. */
static inline int ng_expand_q(const ng_expand* e, double nowMs) {
    if (!e->active) return 256;
    if (ng_anim_off) return 256;   /* transitions off: every reveal lands at once */
    double p = (nowMs - e->t0) / NG_POPUP_EXPAND_MS;
    if (p <= 0.0) return 0;
    if (p >= 1.0) return 256;
    double inv = 1.0 - p;
    double ease = 1.0 - inv * inv * inv;
    int q = (int)(ease * 256.0 + 0.5);
    return q < 0 ? 0 : (q > 256 ? 256 : q);
}

/* ----------------------------------------------------------------- misc ---- */
#define NG_MAX_COLS          64
/* The window the grid asks for, in rows. A screen shows thirty; a page is what is
   held, so scrolling inside a page costs nothing and crossing its edge costs one
   fetch - measured 0.3 ms for the first page of a two-million-row table, 9.5 ms for a
   page two million rows in. Below the visible count the grid would fetch its way
   through an answer a finger is dragging; far above, the memory the window was added
   to avoid. */
#define NG_RESULT_PAGE       1000

/* Rows one answer record may hold. Not a setting anyone can reach: the grid has no
   "fetch more" yet, so this is where an answer quietly ends, and the only honest thing
   to do at it is say so. Overridable at build time so proving the wall holds costs a
   tenth of a second, not a quarter of a million rows (test/test_rows.c builds it at
   100 and reads the answer under ASan).
   Slots a batch's answer list starts with; it doubles from here for as long as the
   batch keeps answering, so the number only decides how many reallocs a typical batch
   costs, never how many answers fit. */
#define NG_SETS_FIRST        8

#ifndef NG_MAX_RESULT_ROWS
#define NG_MAX_RESULT_ROWS   100000
#endif
#define NG_UNDO_LIMIT        128          /* undo steps kept per document */
#define NG_UNDO_GAP_MS       600.0        /* a pause this long ends a typing run,
                                               so the next keystroke starts a new
                                               undo step (SSMS groups like this) */

/* text / SQL buffers (all fixed size: no allocator in the render path) */
#define NG_NAME_MAX          96           /* object names                */
#define NG_PATH_MAX          320          /* one file path. Wider than MAX_PATH
                                               (260) so a long-path pick survives
                                               the trip back into UTF-8, and the
                                               same width as a dialog's text box. */
#define NG_LABEL_MAX         192          /* one UI line of text         */
#define NG_CELL_MAX          512          /* one result grid cell        */
#define NG_MSG_MAX           512          /* one status/message line     */
#define NG_SQL_MAXTOK        1024         /* tokenizer working set       */
#define NG_TEXT_MAX_RUNS     8192         /* colour runs per highlighted line block */
#define NG_SQL_MAXLEN        65536        /* query text limit            */
#define NG_MAX_TREE          4096         /* object explorer nodes       */
#define NG_MAX_FOLDS         256
#define NG_LINT_MAXDIAG      64           /* linter diagnostics the editor store keeps: the
                                               scan reports every problem it finds, the store
                                               holds the first this many (no allocator in the
                                               render path, so the store is a fixed array) */
#define NG_LINT_MAXSEG       256          /* squiggle segments the editor paint maps per frame
                                               across all diagnostics - one per line a range
                                               touches. A range longer than the frame's cap
                                               keeps its first marks; the spans live on the
                                               paint path's stack, like every other cache the
                                               render path refuses to allocate */
#define NG_RECENT_MAX        6            /* paths the Open/Save box offers    */
#define NG_RECENT_LEN        128          /* one of those paths, as shown     */
#define NG_CONN_MAX          15           /* connections the file keeps, newest first */
#define NG_MODAL_BTNGAP      21           /* room between a dialog's last row and its
                                               buttons. Measured, not chosen: at 14 px the
                                               line of complaint sat close enough over the
                                               buttons to read as belonging to them. */
#define NG_CONN_FILE_MAX     12288        /* the whole connections.ini: 15 records,
                                               the widest path plus every field */

#endif /* NG_CONFIG_H */

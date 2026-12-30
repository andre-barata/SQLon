/* SQLon - ui_winzone.h
   The grab bands a borderless window lets the pointer take, so the window can
   be resized from its edges and corners the way a decorated one can. Pure
   geometry: which band a point of a w-by-h window falls in, and nothing else.
   The app decides what a band means (resize here, drag there); the host decides
   how the resize is performed. The band is one UI metric like every other hit
   region in the app - wide enough for a pointer to find without aiming, narrow
   enough that the widgets drawn under it (the scroll bars above all) keep most
   of their own width. */

#ifndef SQLO_UI_WINZONE_H
#define SQLO_UI_WINZONE_H

/* the edge and corner band width, in pixels of the window surface */
#define UI_WINZONE 7

enum {
    UI_WINZONE_NONE = -1,
    UI_WINZONE_N = 0,   /* top edge      */
    UI_WINZONE_S,       /* bottom edge   */
    UI_WINZONE_W,       /* left edge     */
    UI_WINZONE_E,       /* right edge    */
    UI_WINZONE_NW,      /* corners       */
    UI_WINZONE_NE,
    UI_WINZONE_SW,
    UI_WINZONE_SE,
    UI_WINZONE_COUNT
};

/* which band (if any) holds this point of a w-by-h window. The corners are
   checked as corners: a point in two bands is the corner between them. */
NG_MAYBE_UNUSED static int ui_win_zone_at(int x, int y, int w, int h) {
    int west = x < UI_WINZONE, east = x >= w - UI_WINZONE;
    int north = y < UI_WINZONE, south = y >= h - UI_WINZONE;
    if (north) return west ? UI_WINZONE_NW : (east ? UI_WINZONE_NE : UI_WINZONE_N);
    if (south) return west ? UI_WINZONE_SW : (east ? UI_WINZONE_SE : UI_WINZONE_S);
    if (west)  return UI_WINZONE_W;
    if (east)  return UI_WINZONE_E;
    return UI_WINZONE_NONE;
}

#endif /* SQLO_UI_WINZONE_H */
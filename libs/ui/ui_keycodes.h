/*
SQLon - ui_keycodes.h
The key vocabulary: the codes the hosts map their window system's key events onto,
the modifier mask, and the two macros that name a key by the character it types.
Moved here (from src/ui.h, verbatim, values unchanged) because ui_fieldui.h answers
these codes - a library may not include an application header, so the vocabulary
the library speaks lives with the library. src/ui.h includes this file; every
UI_KEY_* name and number is exactly what it was.
*/
#ifndef UI_KEYCODES_H
#define UI_KEYCODES_H

/* keys the host maps its own keycodes onto */
enum {
    UI_KEY_NONE = 0, UI_KEY_LEFT, UI_KEY_RIGHT, UI_KEY_UP, UI_KEY_DOWN,
    UI_KEY_HOME, UI_KEY_END, UI_KEY_PGUP, UI_KEY_PGDN,
    UI_KEY_BACKSPACE, UI_KEY_DELETE, UI_KEY_ENTER, UI_KEY_TAB, UI_KEY_ESC,
    UI_KEY_SPACE, UI_KEY_F1, UI_KEY_F2, UI_KEY_F3, UI_KEY_F4, UI_KEY_F5,
    UI_KEY_F6,                     /* the profiling overlay: see ui_input.h */
    UI_KEY_INS,
    /* The numpad's own +, - and 0: the same three commands, reached the way most
       people reach zoom. They are keys of their own rather than the characters '+'
       and '-': a keyboard's numpad reports itself, and the numlock state decides
       which character it means. */
    UI_KEY_PAD_PLUS, UI_KEY_PAD_MINUS, UI_KEY_PAD_0,
    /* The modifiers arrive as keys of their own. They have to: the mask that came
       with a key event is not a record of when the user let go. See ui_mod_of_key. */
    UI_KEY_SHIFT, UI_KEY_CTRL, UI_KEY_ALT,
    UI_KEY_KINDS
};
enum { UI_SHIFT = 1, UI_CTRL = 2, UI_ALT = 4 };

/* letter keys come through as UI_KEY_LETTER('r') so the shortcut table below
   can be shared by every host */
#define UI_KEY_LETTER_BASE 100
#define UI_KEY_LETTER(c)   (UI_KEY_LETTER_BASE + ((c) - 'a'))

/* A key named by the character it types with no modifier: '-', '=', '0'. Letters have
   their own family above because every shortcut here is spelled with UI_KEY_LETTER;
   this one lets a shortcut be spelled with a symbol without inventing a name. Ctrl++
   is Ctrl+Shift+'=' on keyboards with no unshifted '+', which is why both are bound. */
#define UI_KEY_CHAR_BASE 200
#define UI_KEY_CHAR(c)   (UI_KEY_CHAR_BASE + ((c) - ' '))


#endif /* UI_KEYCODES_H */

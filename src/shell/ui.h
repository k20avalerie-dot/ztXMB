/* The cross menu: categories, columns, side panel and dialogs. */
#ifndef ZRN_XMB_UI_H
#define ZRN_XMB_UI_H
#include "app.h"
#include "images.h"

typedef struct Item Item;
typedef struct Level Level;
typedef void (*Populate)(Level *l);

struct Item {
    char *key;              /* identity across rebuilds */
    char *title, *sub, *value;
    IconRef icon;
    void (*activate)(Item *it);   /* cross */
    void (*options)(Item *it);    /* triangle: fills and shows the panel */
    void (*square)(Item *it);     /* square and the space bar; may be NULL */
    char *arg;              /* owned payload */
    int num;
    bool submenu;           /* opens another column: small arrow */
    bool loading;           /* the sign for a picture that is loading, instead of the icon */
    bool away;              /* what it stands for is not there now: faint icon */
    bool dim;               /* a note such as "There are no titles." */
};

struct Level {
    char *key;              /* e.g. "cat:game", "set:sound", "dir:photo:/x" */
    char *title, *arg;
    const char *icon;       /* categories only */
    Populate populate;      /* builds items from state already in memory */
    GPtrArray *items;
    int sel;
    float pos;              /* animated selection */
};

/* ---- building ---- */
void ui_init(void);
Level *ui_add_category(const char *key, const char *title, const char *icon, Populate p);
Item *ui_item(Level *l, const char *key, const char *title, const char *sub);
void item_icon(Item *it, ImgKind kind, const char *name, const char *fallback);
void ui_note(Level *l, const char *text);
void ui_push(const char *key, const char *title, Populate p, const char *arg);
void ui_pop(void);
void ui_pop_to(int depth);
/* Leaves the lowest open column for which gone() is true and all above it. */
bool ui_leave(bool (*gone)(const Level *l, const char *arg), const char *arg);
/* Puts the cursor of that open column on an item, if it is there. */
void ui_select_item(const char *level_key, const char *item_key);
/* The menu itself is in front: no program, dialog, panel, page or sub-screen. */
bool ui_idle(void);
bool ui_menu_free(void); /* the columns have the controls: nothing is open above them */
/* Rebuilds every open column whose key starts with prefix, keeping the
 * selection on the same item. Call it when the data behind it changed. */
void ui_rebuild(const char *prefix);
void ui_select_category(const char *key, const char *item_key);
const char *ui_category_key(void);
const char *ui_selected_key(void);

/* ---- side panel ---- */
typedef void (*PanelFn)(const char *arg, int num);
void panel_begin(const char *title);
void panel_add(const char *label, bool checked, PanelFn fn, const char *arg, int num);
void panel_swatch(float r, float g, float b);   /* colour chip on the last entry */
void panel_show(void);
void panel_slider(const char *title, const char *icon, int value, int min, int step, PanelFn fn);

/* ---- dialogs ---- */
void dialog_message(const char *title, const char *body);
void dialog_confirm(const char *title, const char *body, const char *yes, PanelFn fn,
                    const char *arg, int num);
void dialog_info(const char *title, const char *icon);
void dialog_line(const char *key, const char *value);
void dialog_busy(const char *body);   /* spinner until dialog_close() */
void dialog_close(void);
bool dialog_is_busy(void);
bool ui_dialog_open(void);
void dialog_capture(const char *body);  /* all input is swallowed ... */
void dialog_capture_done(void);         /* ... until this */
bool ui_level_open(const char *prefix); /* such a column has the focus */

void ui_launching(const char *name);  /* spinner until a window appears */
void ui_launch_done(void);

/* ---- platform side ---- */
void ui_button(Button b, bool repeat);
bool ui_typing(void);        /* the keyboard is for a text, not for the menu */
unsigned ui_repeat_ms(void); /* time to the next repeat of a held direction */
void ui_click(float x, float y, int button);  /* 0 left, 1 right, 2 back */
void ui_wheel(int steps);
void ui_step(float dt);
void ui_draw(int w, int h, float alpha);
void ui_mode_changed(Mode mode);
#endif

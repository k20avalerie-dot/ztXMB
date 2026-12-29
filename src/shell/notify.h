/* General PS3 notification handler:
 * - Transient top-right toasts (notify / notify_ex)
 * - Persistent bottom-right status cards (notify_card_set / notify_card_clear),
 *   reused for Now Playing, downloads, system alerts, etc. */
#ifndef ZRN_XMB_NOTIFY_H
#define ZRN_XMB_NOTIFY_H
#include "audio.h"
#include <stdbool.h>

/* ---- lifecycle (registers org.freedesktop.Notifications on D-Bus) ---- */
void notify_init(void);

/* ---- transient toast (top-right, auto-fades after NOTE_S) ---- */
void notify(const char *icon, const char *text);
void notify_ex(const char *icon, const char *text, Sound sound);
const char *notify_text(void); /* what is on the screen, or NULL */
bool notify_active(void);      /* something is on the screen: keep drawing */
void notify_draw(int w, int h, float s);

/* ---- persistent status card (bottom-right, behind OSK/dialog veil) ---- */
typedef struct {
    const char *id;         /* unique key, e.g. "music" */
    const char *title;
    const char *sub;
    const char *art_path;   /* optional local image path */
    const char *fallback;   /* built-in icon name if no art_path */
    bool has_progress;
    float progress;         /* 0..1 */
    const char *time_left;  /* optional, e.g. "1:34" */
    const char *time_right; /* optional, e.g. "3:00" */
} NotifyCard;

void notify_card_set(const NotifyCard *card);
void notify_card_clear(const char *id);
void notify_cards_draw(int w, int h, float scale, float alpha);

#endif

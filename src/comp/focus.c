/*
 * Keyboard focus is recomputed from the current state by focus_update(), which
 * may be called at any time. Highest wins:
 *   1. exclusive layer surface on overlay, then top
 *   2. on-demand layer surface the user clicked
 *   3. X11 override-redirect window that takes keys, then the active app
 *   4. exclusive layer surface on bottom, then background (the idle menu)
 * So a menu that is late to give up its background focus cannot keep an app
 * from getting the keyboard.
 */
#include <string.h>
#include <time.h>

#include "server.h"

static struct layer *exclusive_layer(struct server *s, int hi, int lo) {
	for (int n = hi; n >= lo; n--) {
		struct layer *found = NULL, *shell = NULL;
		struct output *o;
		wl_list_for_each(o, &s->outputs, link) {
			struct layer *l;
			wl_list_for_each(l, &o->layers[n], link) {
				if (!l->wlr->surface->mapped ||
						l->wlr->current.keyboard_interactive !=
						ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
					continue;
				}
				/* Prefer non-shell overlay surfaces (slurp, pickers, OSDs) over XMB. */
				if (n == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY &&
						!strcmp(l->wlr->namespace, SHELL_NAMESPACE)) {
					if (!shell || o == s->focused_output) {
						shell = l;
					}
					continue;
				}
				if (o == s->focused_output) {
					return l;
				}
				if (!found) {
					found = l;
				}
				break;
			}
		}
		if (found) {
			return found;
		}
		if (shell) {
			return shell;
		}
	}
	return NULL;
}

void focus_update(struct server *s) {
	if (s->quitting) {
		return;
	}

	/* An app under the menu stays "activated": many games minimise or pause
	 * when they are told that they lost it. */
	if (s->activated != s->active) {
		if (s->activated) {
			app_set_activated(s->activated, false);
		}
		s->activated = s->active;
		if (s->activated) {
			app_set_activated(s->activated, true);
		}
	}

	struct layer *l = exclusive_layer(s, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
		ZWLR_LAYER_SHELL_V1_LAYER_TOP);
	if (!l) {
		l = s->focused_layer;
	}
	struct wlr_surface *target = NULL;
	if (!l) {
		struct app *a = s->x11_focus ? s->x11_focus : s->active;
		if (a) {
			target = app_surface(a);
		} else {
			l = exclusive_layer(s, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM,
				ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND);
		}
	}
	if (l) {
		target = l->wlr->surface;
	}

	if (target != s->seat->keyboard_state.focused_surface) {
		/* Popup grabs swallow focus changes. A drag ends by itself and
		 * calls this function again. */
		if (!s->seat->drag && wlr_seat_keyboard_has_grab(s->seat)) {
			wlr_seat_keyboard_end_grab(s->seat);
		}
		if (target) {
			input_enter(s, target);
		} else {
			wlr_seat_keyboard_notify_clear_focus(s->seat);
		}
	}

	bool menu = l && !strcmp(l->wlr->namespace, SHELL_NAMESPACE);
	if (menu != s->menu_shown) {
		s->menu_shown = menu;
		cursor_apply(s);
	}
	pointer_refresh(s);
	pointer_update_constraint(s);
	idle_update(s, NULL);
	shell_send_state(s);
}

/* Raise a and everything that belongs to it, oldest first. */
static void raise(struct app *a, int depth) {
	wlr_scene_node_raise_to_top(&a->tree->node);
	if (depth > 16) {
		return;
	}
	struct app *c;
	wl_list_for_each_reverse(c, &a->s->apps, link) {
		if (c != a && app_parent(c) == a) {
			raise(c, depth + 1);
		}
	}
}

static void send_frame_done_cb(struct wlr_surface *surface, int sx, int sy,
		void *data) {
	(void)sx;
	(void)sy;
	wlr_surface_send_frame_done(surface, data);
}

/* Unstick clients (notably Chromium/Electron on Wayland) whose frame
 * callbacks were skipped while occluded behind another fullscreen app. */
static void wake_app_frames(struct app *a) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (a->type == APP_XDG && a->xdg && a->xdg->base) {
		wlr_xdg_surface_for_each_surface(a->xdg->base, send_frame_done_cb, &now);
	} else {
		struct wlr_surface *surf = app_surface(a);
		if (surf) {
			wlr_surface_for_each_surface(surf, send_frame_done_cb, &now);
		}
	}
	if (a->output && a->output->wlr && a->output->wlr->enabled) {
		wlr_output_schedule_frame(a->output->wlr);
	}
}

void focus_app(struct server *s, struct app *a) {
	if (a && a->mapped) {
		s->active = a;
		if (!s->cycling) {
			wl_list_remove(&a->link);
			wl_list_insert(&s->apps, &a->link);
		}
		raise(app_root(a), 0);
		wlr_scene_node_raise_to_top(&a->tree->node);
		if (a->output) {
			s->focused_output = a->output;
		}
		wake_app_frames(a);
	}
	s->focused_layer = NULL;
	focus_update(s);
}

/* Next (dir > 0) or previous (dir < 0) app relative to the active one. The
 * order is left alone until Super/Alt is released, so repeated presses walk
 * through all apps. */
static void focus_cycle_dir(struct server *s, int dir) {
	if (wl_list_empty(&s->apps)) {
		return;
	}
	bool hide_menu = s->menu_shown;
	s->cycling = true;
	struct app *root = s->active ? app_root(s->active) : NULL;
	struct wl_list *pos = root ? (dir > 0 ? root->link.next : root->link.prev)
		: (dir > 0 ? s->apps.next : s->apps.prev);
	struct app *target = NULL;
	for (int n = wl_list_length(&s->apps) + 1; n > 0;
			n--, pos = dir > 0 ? pos->next : pos->prev) {
		if (pos == &s->apps) {
			continue;
		}
		struct app *a = wl_container_of(pos, a, link);
		if (a == root || app_root(a) != a) {
			continue;
		}
		/* Prefer the window of that app that was used last. */
		struct app *b;
		wl_list_for_each(b, &s->apps, link) {
			if (app_root(b) == a) {
				target = b;
				break;
			}
		}
		if (target) {
			break;
		}
	}
	if (!target && hide_menu && s->active) {
		target = s->active; /* only one app open: Alt+Tab returns to it */
	}
	if (hide_menu) {
		shell_menu_toggle(s);
	}
	if (target) {
		focus_app(s, target);
	}
}

void focus_cycle(struct server *s) {
	focus_cycle_dir(s, 1);
}

void focus_cycle_prev(struct server *s) {
	focus_cycle_dir(s, -1);
}

void focus_cycle_end(struct server *s) {
	if (s->cycling) {
		s->cycling = false;
		focus_app(s, s->active);
	}
}

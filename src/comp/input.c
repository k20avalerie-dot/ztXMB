/* Seat, keyboards, key bindings, idle inhibitors. */
#include <stdlib.h>
#include <linux/input-event-codes.h>
#include <libinput.h>
#include <wlr/backend/libinput.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <xkbcommon/xkbcommon.h>

#include "server.h"

#define TAP_MAX_MS 1000

struct keyboard {
	struct wl_list link;
	struct server *s;
	struct wlr_keyboard *wlr;
	struct wl_listener key, modifiers, destroy;
};

/* --- idle ------------------------------------------------------------------ */

void server_activity(struct server *s) {
	wlr_idle_notifier_v1_notify_activity(s->idle_notifier, s->seat);
}

void idle_update(struct server *s, struct wlr_idle_inhibitor_v1 *skip) {
	bool inhibited = false;
	struct wlr_idle_inhibitor_v1 *i;
	wl_list_for_each(i, &s->idle_inhibit->inhibitors, link) {
		inhibited |= i != skip && i->surface->mapped;
	}
	wlr_idle_notifier_v1_set_inhibited(s->idle_notifier, inhibited);
}

struct inhibitor {
	struct server *s;
	struct wl_listener destroy;
};

static void on_inhibitor_destroy(struct wl_listener *l, void *data) {
	struct inhibitor *i = wl_container_of(l, i, destroy);
	if (!i->s->quitting) {
		idle_update(i->s, data);
	}
	unlisten(&i->destroy);
	free(i);
}

static void on_new_inhibitor(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, new_inhibitor);
	struct wlr_idle_inhibitor_v1 *wlr = data;
	struct inhibitor *i = calloc(1, sizeof(*i));
	if (i) {
		i->s = s;
		listen(&wlr->events.destroy, &i->destroy, on_inhibitor_destroy);
	}
	idle_update(s, NULL);
}

/* --- keys the compositor keeps to itself ------------------------------------ */

static bool is_eaten(struct server *s, uint32_t code, bool forget) {
	for (int i = 0; i < s->eaten_count; i++) {
		if (s->eaten[i] == code) {
			if (forget) {
				s->eaten[i] = s->eaten[--s->eaten_count];
			}
			return true;
		}
	}
	return false;
}

/* Give a surface the keyboard, without telling it about keys that we ate. */
void input_enter(struct server *s, struct wlr_surface *surface) {
	struct wlr_keyboard *kb = wlr_seat_get_keyboard(s->seat);
	if (!kb) {
		wlr_seat_keyboard_notify_enter(s->seat, surface, NULL, 0, NULL);
		return;
	}
	uint32_t codes[WLR_KEYBOARD_KEYS_CAP];
	size_t n = 0;
	for (size_t i = 0; i < kb->num_keycodes; i++) {
		if (!is_eaten(s, kb->keycodes[i], false)) {
			codes[n++] = kb->keycodes[i];
		}
	}
	wlr_seat_keyboard_notify_enter(s->seat, surface, codes, n, &kb->modifiers);
}

/* Something else happened while Super was down, so it was not a tap. */
void input_eat_super(struct server *s) {
	s->super_tap = false;
}

static int on_repeat(void *data) {
	struct server *s = data;
	if (s->repeat_cmd < 0) {
		return 0;
	}
	spawn_detached(s->conf.cmd[s->repeat_cmd]);
	wl_event_source_timer_update(s->repeat_timer, 100);
	return 0;
}

static bool media_key(struct server *s, xkb_keysym_t sym, uint32_t code) {
	static const struct { xkb_keysym_t sym; enum media_cmd cmd; bool repeat; }
	keys[] = {
		{XKB_KEY_XF86AudioRaiseVolume, CMD_VOLUME_UP, true},
		{XKB_KEY_XF86AudioLowerVolume, CMD_VOLUME_DOWN, true},
		{XKB_KEY_XF86AudioMute, CMD_MUTE, false},
		{XKB_KEY_XF86AudioMicMute, CMD_MIC_MUTE, false},
		{XKB_KEY_XF86MonBrightnessUp, CMD_BRIGHTNESS_UP, true},
		{XKB_KEY_XF86MonBrightnessDown, CMD_BRIGHTNESS_DOWN, true},
		{XKB_KEY_XF86AudioPlay, CMD_PLAY, false},
		{XKB_KEY_XF86AudioNext, CMD_NEXT, false},
		{XKB_KEY_XF86AudioPrev, CMD_PREV, false},
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
		const char *cmd = s->conf.cmd[keys[i].cmd];
		if (keys[i].sym != sym || !cmd || !*cmd) {
			continue; /* without a command the key goes to the app */
		}
		spawn_detached(cmd);
		if (keys[i].repeat) {
			s->repeat_cmd = keys[i].cmd;
			s->repeat_key = code;
			wl_event_source_timer_update(s->repeat_timer, s->conf.repeat_delay);
		}
		return true;
	}
	return false;
}

static bool binding(struct server *s, uint32_t mods, xkb_keysym_t sym,
		uint32_t code) {
	mods &= WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT | WLR_MODIFIER_SHIFT |
		WLR_MODIFIER_LOGO;
	const uint32_t ctrl_alt = WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT;

	unsigned vt = 0;
	if (sym >= XKB_KEY_XF86Switch_VT_1 && sym <= XKB_KEY_XF86Switch_VT_12) {
		vt = sym - XKB_KEY_XF86Switch_VT_1 + 1;
	} else if (mods == ctrl_alt && sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12) {
		vt = sym - XKB_KEY_F1 + 1;
	}
	if (vt) {
		lease_change_vt(s, vt);
		return true;
	}
	if (mods == ctrl_alt && (sym == XKB_KEY_BackSpace ||
			sym == XKB_KEY_Terminate_Server)) {
		wlr_log(WLR_INFO, "Ctrl+Alt+Backspace: quitting");
		wl_display_terminate(s->display);
		return true;
	}
	if (mods == WLR_MODIFIER_ALT && sym == XKB_KEY_F4) {
		if (s->active) {
			app_close(s->active);
		}
		return true;
	}
	if (sym == XKB_KEY_Print && s->conf.cmd[CMD_SCREENSHOT_FULL] &&
			*s->conf.cmd[CMD_SCREENSHOT_FULL]) {
		spawn_detached(s->conf.cmd[CMD_SCREENSHOT_FULL]);
		return true;
	}
	if (mods == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT) &&
			(sym == XKB_KEY_s || sym == XKB_KEY_S) &&
			s->conf.cmd[CMD_SCREENSHOT_REGION] &&
			*s->conf.cmd[CMD_SCREENSHOT_REGION]) {
		spawn_detached(s->conf.cmd[CMD_SCREENSHOT_REGION]);
		return true;
	}
	if ((mods == WLR_MODIFIER_LOGO || mods == WLR_MODIFIER_ALT) &&
			sym == XKB_KEY_Tab) {
		focus_cycle(s);
		return true;
	}
	if ((mods == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT) ||
			mods == (WLR_MODIFIER_ALT | WLR_MODIFIER_SHIFT)) &&
			(sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab)) {
		focus_cycle_prev(s);
		return true;
	}
	return media_key(s, sym, code);
}

static void on_key(struct wl_listener *l, void *data) {
	struct keyboard *k = wl_container_of(l, k, key);
	struct server *s = k->s;
	struct wlr_keyboard_key_event *e = data;
	bool pressed = e->state == WL_KEYBOARD_KEY_STATE_PRESSED;
	server_activity(s);
	if (!k->wlr->keymap) {
		return; /* virtual keyboard that has not sent one yet */
	}
	wlr_seat_set_keyboard(s->seat, k->wlr);

	/* Look at the plain key as well, so that bindings work in any layout. */
	const xkb_keysym_t *syms, *raw;
	int n = xkb_state_key_get_syms(k->wlr->xkb_state, e->keycode + 8, &syms);
	int m = xkb_keymap_key_get_syms_by_level(k->wlr->keymap, e->keycode + 8,
		0, 0, &raw);
	bool super = false, alt = false;
	for (int i = 0; i < m; i++) {
		super |= raw[i] == XKB_KEY_Super_L || raw[i] == XKB_KEY_Super_R;
		alt |= raw[i] == XKB_KEY_Alt_L || raw[i] == XKB_KEY_Alt_R;
	}

	if (!pressed) {
		if (s->repeat_cmd >= 0 && e->keycode == s->repeat_key) {
			s->repeat_cmd = -1;
			wl_event_source_timer_update(s->repeat_timer, 0);
		}
		if (super || alt) {
			focus_cycle_end(s);
		}
		if (super) {
			if (s->super_tap && e->time_msec - s->super_time < TAP_MAX_MS) {
				shell_menu_toggle(s);
			}
			s->super_tap = false;
		}
		if (!is_eaten(s, e->keycode, true)) {
			wlr_seat_keyboard_notify_key(s->seat, e->time_msec, e->keycode,
				e->state);
		}
		return;
	}

	/* Claim the key first: a binding may move the focus, and the next app
	 * must not be told that this key is down. */
	bool eat = super, claimed = s->eaten_count < MAX_KEYS &&
		!is_eaten(s, e->keycode, false);
	if (claimed) {
		s->eaten[s->eaten_count++] = e->keycode;
	}
	if (super) {
		s->super_tap = k->wlr->num_keycodes <= 1 &&
			s->seat->pointer_state.button_count == 0;
		s->super_time = e->time_msec;
	} else {
		input_eat_super(s);
		uint32_t mods = wlr_keyboard_get_modifiers(k->wlr);
		for (int i = 0; i < n && !eat; i++) {
			eat = binding(s, mods, syms[i], e->keycode);
		}
		for (int i = 0; i < m && !eat; i++) {
			eat = binding(s, mods, raw[i], e->keycode);
		}
	}
	if (!eat) {
		if (claimed) {
			is_eaten(s, e->keycode, true);
		}
		wlr_seat_keyboard_notify_key(s->seat, e->time_msec, e->keycode,
			e->state);
	}
}

static void on_modifiers(struct wl_listener *l, void *data) {
	struct keyboard *k = wl_container_of(l, k, modifiers);
	wlr_seat_set_keyboard(k->s->seat, k->wlr);
	wlr_seat_keyboard_notify_modifiers(k->s->seat, &k->wlr->modifiers);
}

static void update_caps(struct server *s) {
	uint32_t caps = 0;
	if (s->pointer_count > 0) {
		caps |= WL_SEAT_CAPABILITY_POINTER;
	}
	if (!wl_list_empty(&s->keyboards)) {
		caps |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	wlr_seat_set_capabilities(s->seat, caps);
}

static void on_keyboard_destroy(struct wl_listener *l, void *data) {
	struct keyboard *k = wl_container_of(l, k, destroy);
	struct server *s = k->s;
	unlisten(&k->key);
	unlisten(&k->modifiers);
	unlisten(&k->destroy);
	wl_list_remove(&k->link);
	if (!s->quitting) {
		s->super_tap = false;
		s->eaten_count = 0;
		s->repeat_cmd = -1;
		wl_event_source_timer_update(s->repeat_timer, 0);
		focus_cycle_end(s);
		update_caps(s);
	}
	free(k);
}

static void add_keyboard(struct server *s, struct wlr_keyboard *wlr,
		bool virtual) {
	struct keyboard *k = calloc(1, sizeof(*k));
	if (!k) {
		return;
	}
	k->s = s;
	k->wlr = wlr;
	if (!virtual) {
		/* NULL names: XKB_DEFAULT_LAYOUT and friends. */
		struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *map = ctx ? xkb_keymap_new_from_names(ctx, NULL,
			XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
		if (!map && ctx) {
			wlr_log(WLR_ERROR, "bad XKB_DEFAULT_* settings, using 'us'");
			struct xkb_rule_names us = {.rules = "evdev", .model = "pc105",
				.layout = "us", .variant = "", .options = ""};
			map = xkb_keymap_new_from_names(ctx, &us,
				XKB_KEYMAP_COMPILE_NO_FLAGS);
		}
		wlr_keyboard_set_keymap(wlr, map);
		xkb_keymap_unref(map);
		xkb_context_unref(ctx);
	}
	wlr_keyboard_set_repeat_info(wlr, s->conf.repeat_rate, s->conf.repeat_delay);
	listen(&wlr->events.key, &k->key, on_key);
	listen(&wlr->events.modifiers, &k->modifiers, on_modifiers);
	listen(&wlr->base.events.destroy, &k->destroy, on_keyboard_destroy);
	wl_list_insert(&s->keyboards, &k->link);
	if (!virtual || !wlr_seat_get_keyboard(s->seat)) {
		wlr_seat_set_keyboard(s->seat, wlr);
	}
	update_caps(s);
}

/* --- devices ------------------------------------------------------------------ */

static void configure_pointer(struct server *s, struct wlr_input_device *dev) {
	if (!wlr_input_device_is_libinput(dev)) {
		return;
	}
	struct libinput_device *li = wlr_libinput_get_device_handle(dev);
	if (libinput_device_config_tap_get_finger_count(li) == 0) {
		return; /* not a touchpad */
	}
	libinput_device_config_tap_set_enabled(li, s->conf.tap ?
		LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED);
	if (libinput_device_config_scroll_has_natural_scroll(li)) {
		libinput_device_config_scroll_set_natural_scroll_enabled(li,
			s->conf.natural_scroll);
	}
}

struct pointer_dev {
	struct server *s;
	struct wl_listener destroy;
};

static void on_pointer_destroy(struct wl_listener *l, void *data) {
	struct pointer_dev *p = wl_container_of(l, p, destroy);
	p->s->pointer_count--;
	if (!p->s->quitting) {
		update_caps(p->s);
	}
	unlisten(&p->destroy);
	free(p);
}

static void add_pointer(struct server *s, struct wlr_input_device *dev) {
	struct pointer_dev *p = calloc(1, sizeof(*p));
	if (!p) {
		return;
	}
	p->s = s;
	listen(&dev->events.destroy, &p->destroy, on_pointer_destroy);
	s->pointer_count++;
	configure_pointer(s, dev);
	pointer_add(s, dev);
	update_caps(s);
}

static void on_new_input(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, new_input);
	struct wlr_input_device *dev = data;
	wlr_log(WLR_INFO, "input: %s", dev->name ? dev->name : "?");
	if (dev->type == WLR_INPUT_DEVICE_KEYBOARD) {
		add_keyboard(s, wlr_keyboard_from_input_device(dev), false);
	} else if (dev->type == WLR_INPUT_DEVICE_POINTER) {
		add_pointer(s, dev);
	}
}

static void on_new_virtual_keyboard(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, new_virtual_keyboard);
	struct wlr_virtual_keyboard_v1 *vk = data;
	add_keyboard(s, &vk->keyboard, true);
}

static void on_new_virtual_pointer(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, new_virtual_pointer);
	struct wlr_virtual_pointer_v1_new_pointer_event *e = data;
	add_pointer(s, &e->new_pointer->pointer.base);
}

/* --- clipboard ------------------------------------------------------------------ */

static void on_set_selection(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, set_selection);
	struct wlr_seat_request_set_selection_event *e = data;
	wlr_seat_set_selection(s->seat, e->source, e->serial);
}

static void on_set_primary(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, set_primary);
	struct wlr_seat_request_set_primary_selection_event *e = data;
	wlr_seat_set_primary_selection(s->seat, e->source, e->serial);
}

void input_init(struct server *s) {
	wl_list_init(&s->keyboards);
	s->repeat_cmd = -1;
	s->repeat_timer = wl_event_loop_add_timer(s->loop, on_repeat, s);
	s->seat = wlr_seat_create(s->display, "seat0");
	s->idle_notifier = wlr_idle_notifier_v1_create(s->display);
	s->idle_inhibit = wlr_idle_inhibit_v1_create(s->display);
	listen(&s->idle_inhibit->events.new_inhibitor, &s->new_inhibitor,
		on_new_inhibitor);
	listen(&s->backend->events.new_input, &s->new_input, on_new_input);
	listen(&wlr_virtual_keyboard_manager_v1_create(s->display)
		->events.new_virtual_keyboard, &s->new_virtual_keyboard,
		on_new_virtual_keyboard);
	listen(&wlr_virtual_pointer_manager_v1_create(s->display)
		->events.new_virtual_pointer, &s->new_virtual_pointer,
		on_new_virtual_pointer);
	listen(&s->seat->events.request_set_selection, &s->set_selection,
		on_set_selection);
	listen(&s->seat->events.request_set_primary_selection, &s->set_primary,
		on_set_primary);
}

void input_finish(struct server *s) {
	unlisten(&s->new_inhibitor);
	unlisten(&s->new_input);
	unlisten(&s->new_virtual_keyboard);
	unlisten(&s->new_virtual_pointer);
	unlisten(&s->set_selection);
	unlisten(&s->set_primary);
	wl_event_source_remove(s->repeat_timer);
}

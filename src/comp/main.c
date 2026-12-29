/* zrn-xmb-comp: start-up, renderer, shutdown. */
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_foreign_registry.h>
#include <wlr/types/wlr_xdg_foreign_v1.h>
#include <wlr/types/wlr_xdg_foreign_v2.h>
#include <wlr/types/wlr_xdg_output_v1.h>

#include "server.h"

/* --- renderer ------------------------------------------------------------------ */

static void on_renderer_lost(struct wl_listener *l, void *data);

/* The GPU was reset and its context is dead. Make a new renderer, move all
 * outputs over, then drop the old one. The driver may need a moment. */
static int recreate_renderer(void *data) {
	struct server *s = data;
	struct wlr_renderer *renderer = wlr_renderer_autocreate(s->backend);
	struct wlr_allocator *allocator = renderer ?
		wlr_allocator_autocreate(s->backend, renderer) : NULL;
	if (!allocator) {
		wlr_log(WLR_ERROR, "GPU not back yet, trying again");
		if (renderer) {
			wlr_renderer_destroy(renderer);
		}
		wl_event_source_timer_update(s->renderer_timer, 1000);
		return 0;
	}
	struct wlr_renderer *old_renderer = s->renderer;
	struct wlr_allocator *old_allocator = s->allocator;
	unlisten(&s->renderer_lost);
	s->renderer = renderer;
	s->allocator = allocator;
	listen(&renderer->events.lost, &s->renderer_lost, on_renderer_lost);
	wlr_compositor_set_renderer(s->compositor, renderer);
	output_reset_render(s);
	wlr_allocator_destroy(old_allocator);
	wlr_renderer_destroy(old_renderer);
	wlr_log(WLR_INFO, "renderer replaced");
	return 0;
}

static void on_renderer_lost(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, renderer_lost);
	wlr_log(WLR_ERROR, "GPU reset: replacing the renderer");
	/* Not here: the renderer is in the middle of something. */
	wl_event_source_timer_update(s->renderer_timer, 1);
}

static bool want_explicit_sync(int drm_fd) {
	const char *env = getenv("ZRN_EXPLICIT_SYNC");
	if (env && *env) {
		return !strcmp(env, "1");
	}
	drmVersionPtr v = drmGetVersion(drm_fd);
	if (!v) {
		return false;
	}
	bool nvidia = v->name && !strcmp(v->name, "nvidia-drm");
	drmFreeVersion(v);
	return nvidia;
}

static bool renderer_init(struct server *s) {
	s->renderer = wlr_renderer_autocreate(s->backend);
	if (!s->renderer) {
		return false;
	}
	s->allocator = wlr_allocator_autocreate(s->backend, s->renderer);
	if (!s->allocator) {
		return false;
	}
	s->renderer_timer = wl_event_loop_add_timer(s->loop, recreate_renderer, s);
	listen(&s->renderer->events.lost, &s->renderer_lost, on_renderer_lost);

	wlr_renderer_init_wl_shm(s->renderer, s->display);
	if (wlr_renderer_get_texture_formats(s->renderer, WLR_BUFFER_CAP_DMABUF)) {
		struct wlr_linux_dmabuf_v1 *dmabuf =
			wlr_linux_dmabuf_v1_create_with_renderer(s->display, 5, s->renderer);
		if (dmabuf) {
			wlr_scene_set_linux_dmabuf_v1(s->scene, dmabuf);
		}
	}
	/* Explicit sync, without which NVIDIA shows stale or torn frames.
	 * On non-NVIDIA drivers (implicit sync), wlroots 0.20 + Chromium/Electron
	 * can wedge frame presentation across full occlusion / Alt+Tab. */
	int drm_fd = wlr_renderer_get_drm_fd(s->renderer);
	if (drm_fd >= 0 && s->renderer->features.timeline &&
			s->backend->features.timeline && want_explicit_sync(drm_fd)) {
		wlr_linux_drm_syncobj_manager_v1_create(s->display, 1, drm_fd);
		wlr_log(WLR_INFO, "explicit sync enabled");
	} else {
		wlr_log(WLR_INFO, "explicit sync disabled (using implicit sync)");
	}
	return true;
}

/* --- set-up ----------------------------------------------------------------------- */

static void scene_init(struct server *s) {
	static const float red[4] = {0.25f, 0, 0, 1};
	s->scene = wlr_scene_create();
	struct wlr_scene_tree *root = &s->scene->tree;
	s->alarm = wlr_scene_rect_create(root, 0, 0, red);
	wlr_scene_node_set_enabled(&s->alarm->node, false);
	s->layers[ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND] = wlr_scene_tree_create(root);
	s->layers[ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM] = wlr_scene_tree_create(root);
	s->apps_tree = wlr_scene_tree_create(root);
	s->unmanaged_tree = wlr_scene_tree_create(root);
	s->layers[ZWLR_LAYER_SHELL_V1_LAYER_TOP] = wlr_scene_tree_create(root);
	s->layers[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY] = wlr_scene_tree_create(root);
	s->drag_tree = wlr_scene_tree_create(root);
}

/* Protocols that wlroots handles without our help. */
static void globals_init(struct server *s) {
	struct wl_display *d = s->display;
	wlr_subcompositor_create(d);
	wlr_data_device_manager_create(d);
	wlr_primary_selection_v1_device_manager_create(d);
	wlr_data_control_manager_v1_create(d);
	wlr_ext_data_control_manager_v1_create(d, 1);
	wlr_viewporter_create(d);
	wlr_single_pixel_buffer_manager_v1_create(d);
	wlr_fractional_scale_manager_v1_create(d, 1);
	wlr_presentation_create(d, s->backend, 2);
	wlr_screencopy_manager_v1_create(d);
	wlr_ext_image_copy_capture_manager_v1_create(d, 1);
	wlr_ext_output_image_capture_source_manager_v1_create(d, 1);
	wlr_scene_set_gamma_control_manager_v1(s->scene,
		wlr_gamma_control_manager_v1_create(d));
	struct wlr_xdg_foreign_registry *reg = wlr_xdg_foreign_registry_create(d);
	wlr_xdg_foreign_v1_create(d, reg);
	wlr_xdg_foreign_v2_create(d, reg);
	/* Older GTK apps ask through this one. */
	wlr_server_decoration_manager_set_default_mode(
		wlr_server_decoration_manager_create(d),
		WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);
}

static void on_session_active(struct wl_listener *l, void *data) {
	struct server *s = wl_container_of(l, s, session_active);
	wlr_log(WLR_INFO, "session %s", s->session->active ? "active" : "inactive");
	if (s->session->active) {
		gamepad_scan(s);
		output_plan_soon(s);
	}
	lease_session(s);
}

static int on_signal(int sig, void *data) {
	struct server *s = data;
	if (sig == SIGCHLD) {
		shell_reap(s);
		lease_reap(s);
	} else {
		wl_display_terminate(s->display);
	}
	return 0;
}

static bool server_init(struct server *s) {
	s->display = wl_display_create();
	s->loop = wl_display_get_event_loop(s->display);
	/* A busy client must not be cut off by a 1000 Hz mouse. */
	wl_display_set_default_max_buffer_size(s->display, 1024 * 1024);

	static const int sigs[] = {SIGINT, SIGTERM, SIGCHLD};
	for (int i = 0; i < 3; i++) {
		s->sig[i] = wl_event_loop_add_signal(s->loop, sigs[i], on_signal, s);
	}
	signal(SIGPIPE, SIG_IGN);

	s->backend = wlr_backend_autocreate(s->loop, &s->session);
	if (!s->backend) {
		wlr_log(WLR_ERROR, "no backend: is this a login on a local seat?");
		return false;
	}
	scene_init(s);
	if (!renderer_init(s)) {
		wlr_log(WLR_ERROR, "cannot create a renderer");
		return false;
	}
	s->compositor = wlr_compositor_create(s->display, 6, s->renderer);
	globals_init(s);

	testhooks_init(s); /* before output_init: it renames new outputs */
	output_init(s);
	lease_init(s);
	wlr_xdg_output_manager_v1_create(s->display, s->layout);
	input_init(s);
	pointer_init(s);
	app_init(s);
	layer_init(s);
	shell_init(s);
	gamepad_init(s);
	if (s->session) {
		listen(&s->session->events.active, &s->session_active,
			on_session_active);
	}
	return true;
}

static void server_finish(struct server *s) {
	s->quitting = true;
	testhooks_finish(s);
	unlisten(&s->session_active);
	unlisten(&s->renderer_lost);
	wl_event_source_remove(s->renderer_timer);
	shell_finish(s);
	gamepad_finish(s);
	xwayland_finish(s);
	wl_display_destroy_clients(s->display);
	layer_finish(s);
	app_finish(s);
	pointer_finish(s);
	input_finish(s);
	output_finish(s);
	lease_finish(s);
	wlr_backend_destroy(s->backend); /* outputs and input devices go here */
	wlr_scene_node_destroy(&s->scene->tree.node);
	wlr_cursor_destroy(s->cursor);
	wlr_xcursor_manager_destroy(s->xcursor);
	wlr_allocator_destroy(s->allocator);
	wlr_renderer_destroy(s->renderer);
	for (int i = 0; i < 3; i++) {
		wl_event_source_remove(s->sig[i]);
	}
	wl_display_destroy(s->display);
}

static void export_environment(struct server *s) {
	if (s->session || s->test_mode) {
		spawn_detached("command -v dbus-update-activation-environment "
			">/dev/null && exec dbus-update-activation-environment --systemd "
			"WAYLAND_DISPLAY XDG_CURRENT_DESKTOP ${DISPLAY:+DISPLAY}");
	}
}

int main(int argc, char **argv) {
	static struct server server;
	struct server *s = &server;
	enum wlr_log_importance level = WLR_INFO;
	const char *config = NULL;
	s->shell_cmd = "zrn-xmb-shell";

	int c;
	while ((c = getopt(argc, argv, "s:c:dhv")) != -1) {
		switch (c) {
		case 's':
			s->shell_cmd = optarg;
			break;
		case 'c':
			config = optarg;
			break;
		case 'd':
			level = WLR_DEBUG;
			break;
		case 'v':
			puts("zrn-xmb-comp " ZRN_VERSION);
			return 0;
		default:
			fprintf(c == 'h' ? stdout : stderr,
				"usage: %s [-d] [-c CONFIG] [-s SHELL_COMMAND]\n", argv[0]);
			return c == 'h' ? 0 : 2;
		}
	}
	wlr_log_init(level, NULL);
	if (!getenv("XDG_RUNTIME_DIR")) {
		wlr_log(WLR_ERROR, "XDG_RUNTIME_DIR is not set");
		return 1;
	}
	raise_fd_limit();
	config_load(&s->conf, config);

	if (!server_init(s)) {
		return 1;
	}
	const char *socket = wl_display_add_socket_auto(s->display);
	if (!socket) {
		wlr_log_errno(WLR_ERROR, "cannot create a Wayland socket");
		server_finish(s);
		return 1;
	}
	setenv("WAYLAND_DISPLAY", socket, true);
	setenv("XDG_CURRENT_DESKTOP", "zrn-xmb", true);
	setenv("XDG_SESSION_TYPE", "wayland", true);
	xwayland_init(s);

	if (!wlr_backend_start(s->backend)) {
		wlr_log(WLR_ERROR, "cannot start the backend");
		server_finish(s);
		return 1;
	}
	export_environment(s);
	wlr_log(WLR_INFO, "running on %s", socket);
	shell_start(s);
	wl_display_run(s->display);

	wlr_log(WLR_INFO, "shutting down");
	server_finish(s);
	config_free(&s->conf);
	return 0;
}

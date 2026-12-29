/* wlr-layer-shell surfaces, including the menu shell's. */
#include <stdlib.h>
#include <string.h>

#include "server.h"

static void arrange_pass(struct output *o, bool exclusive) {
	for (int n = 3; n >= 0; n--) {
		struct layer *l;
		wl_list_for_each_reverse(l, &o->layers[n], link) {
			if (l->wlr->initialized &&
					(l->wlr->current.exclusive_zone > 0) == exclusive) {
				wlr_scene_layer_surface_v1_configure(l->scene, &o->box,
					&o->usable);
			}
		}
	}
}

void layer_arrange(struct output *o) {
	struct wlr_box old = o->usable;
	o->usable = o->box;
	arrange_pass(o, true);
	arrange_pass(o, false);
	if (wlr_box_equal(&old, &o->usable)) {
		return;
	}
	struct app *a;
	wl_list_for_each(a, &o->s->apps, link) {
		if (a->output == o) {
			app_layout(a);
		}
	}
}

static void order_overlay(struct layer *l) {
	if (!l->output || l->wlr->current.layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
		return;
	}
	if (!strcmp(l->wlr->namespace, SHELL_NAMESPACE)) {
		wlr_scene_node_lower_to_bottom(&l->scene->tree->node);
	} else {
		wlr_scene_node_raise_to_top(&l->scene->tree->node);
	}
}

static void on_map(struct wl_listener *listener, void *data) {
	struct layer *l = wl_container_of(listener, l, map);
	if (l->output) {
		order_overlay(l);
		layer_arrange(l->output);
	}
	focus_update(l->s);
}

static void on_unmap(struct wl_listener *listener, void *data) {
	struct layer *l = wl_container_of(listener, l, unmap);
	if (l->s->focused_layer == l) {
		l->s->focused_layer = NULL;
	}
	if (l->output) {
		layer_arrange(l->output);
	}
	focus_update(l->s);
}

static void on_commit(struct wl_listener *listener, void *data) {
	struct layer *l = wl_container_of(listener, l, commit);
	struct wlr_layer_surface_v1_state *st = &l->wlr->current;
	if (!l->output || !l->wlr->initialized ||
			(!l->wlr->initial_commit && !st->committed)) {
		return;
	}
	if (st->committed & WLR_LAYER_SURFACE_V1_STATE_LAYER) {
		wlr_scene_node_reparent(&l->scene->tree->node, l->s->layers[st->layer]);
		if (st->layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
			order_overlay(l);
		} else {
			wlr_scene_node_raise_to_top(&l->scene->tree->node);
		}
		wl_list_remove(&l->link);
		wl_list_insert(&l->output->layers[st->layer], &l->link);
	}
	if (st->keyboard_interactive ==
			ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE &&
			l->s->focused_layer == l) {
		l->s->focused_layer = NULL;
	}
	/* Focus changes alone must not cost the client a new configure. */
	if (l->wlr->initial_commit || (st->committed &
			~(uint32_t)WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)) {
		layer_arrange(l->output);
	}
	if (l->wlr->surface->mapped) {
		if (st->layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
			order_overlay(l);
		}
		focus_update(l->s);
	}
}

static void on_new_popup(struct wl_listener *listener, void *data) {
	struct layer *l = wl_container_of(listener, l, new_popup);
	popup_create(data, l->scene->tree, l);
}

static void on_destroy(struct wl_listener *listener, void *data) {
	struct layer *l = wl_container_of(listener, l, destroy);
	/* wlroots emits unmap first; the scene helper frees the tree. */
	unlisten(&l->map);
	unlisten(&l->unmap);
	unlisten(&l->commit);
	unlisten(&l->new_popup);
	unlisten(&l->destroy);
	wl_list_remove(&l->link);
	free(l);
}

/* An output goes away. The menu makes one surface per output, so its surface
 * is closed; everything else moves, if there is somewhere to go. */
void layer_evacuate(struct output *from, struct output *to) {
	for (int n = 0; n < 4; n++) {
		struct layer *l, *tmp;
		wl_list_for_each_safe(l, tmp, &from->layers[n], link) {
			if (!to || !strcmp(l->wlr->namespace, SHELL_NAMESPACE)) {
				wlr_layer_surface_v1_destroy(l->wlr);
				continue;
			}
			wl_list_remove(&l->link);
			wl_list_insert(&to->layers[n], &l->link);
			l->output = to;
			l->wlr->output = to->wlr;
		}
	}
	if (to) {
		layer_arrange(to);
	}
}

static void on_new_layer(struct wl_listener *listener, void *data) {
	struct server *s = wl_container_of(listener, s, new_layer);
	struct wlr_layer_surface_v1 *wlr = data;
	struct output *o = wlr->output ? wlr->output->data : output_target(s);
	if (!o || !o->in_layout) {
		wlr_layer_surface_v1_destroy(wlr); /* sends closed */
		return;
	}
	wlr->output = o->wlr;

	struct layer *l = calloc(1, sizeof(*l));
	if (l) {
		l->scene = wlr_scene_layer_surface_v1_create(
			s->layers[wlr->pending.layer], wlr);
	}
	if (!l || !l->scene) {
		free(l);
		wl_resource_post_no_memory(wlr->resource);
		return;
	}
	l->kind = OWNER_LAYER;
	l->s = s;
	l->wlr = wlr;
	l->output = o;
	l->scene->tree->node.data = l;
	wlr->data = l;
	wl_list_insert(&o->layers[wlr->pending.layer], &l->link);

	listen(&wlr->surface->events.map, &l->map, on_map);
	listen(&wlr->surface->events.unmap, &l->unmap, on_unmap);
	listen(&wlr->surface->events.commit, &l->commit, on_commit);
	listen(&wlr->events.new_popup, &l->new_popup, on_new_popup);
	listen(&wlr->events.destroy, &l->destroy, on_destroy);
}

void layer_init(struct server *s) {
	struct wlr_layer_shell_v1 *shell = wlr_layer_shell_v1_create(s->display, 5);
	listen(&shell->events.new_surface, &s->new_layer, on_new_layer);
}

void layer_finish(struct server *s) {
	unlisten(&s->new_layer);
}

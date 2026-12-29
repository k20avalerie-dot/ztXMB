#include "vis_audio.h"
#include <string.h>

#ifdef __APPLE__
void vis_audio_start(void) {}
void vis_audio_stop(void) {}
void vis_audio_read(float *left, float *right, int count)
{
    memset(left, 0, (size_t)count * sizeof(float));
    memset(right, 0, (size_t)count * sizeof(float));
}
#else
#include <glib.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <stdint.h>

#define RING_SIZE 4096

static struct {
    struct pw_thread_loop *loop;
    struct pw_stream *stream;
    float left[RING_SIZE];
    float right[RING_SIZE];
    uint32_t write_pos;
    bool running;
} cap;

static void on_process(void *userdata)
{
    (void)userdata;
    struct pw_buffer *b = pw_stream_dequeue_buffer(cap.stream);
    if (!b)
        return;
    struct spa_buffer *buf = b->buffer;
    float *data = buf->datas[0].data;
    if (data && buf->datas[0].chunk->size > 0) {
        uint32_t nbytes = buf->datas[0].chunk->size;
        uint32_t frames = nbytes / (2 * sizeof(float));
        uint32_t w = g_atomic_int_get((int *)&cap.write_pos);
        for (uint32_t i = 0; i < frames; i++) {
            uint32_t idx = (w + i) & (RING_SIZE - 1);
            cap.left[idx] = data[i * 2];
            cap.right[idx] = data[i * 2 + 1];
        }
        g_atomic_int_set((int *)&cap.write_pos, (int)((w + frames) & (RING_SIZE - 1)));
    }
    pw_stream_queue_buffer(cap.stream, b);
}

static const struct pw_stream_events stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .process = on_process,
};

void vis_audio_start(void)
{
    if (cap.running)
        return;
    pw_init(NULL, NULL);
    cap.loop = pw_thread_loop_new("zrn-vis-audio", NULL);
    if (!cap.loop)
        return;
    struct pw_properties *props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Music",
        PW_KEY_STREAM_CAPTURE_SINK, "true",
        PW_KEY_APP_NAME, "ztXMB Visualizer",
        NULL);
    cap.stream = pw_stream_new_simple(
        pw_thread_loop_get_loop(cap.loop),
        "zrn-vis-capture",
        props,
        &stream_events,
        NULL);
    if (!cap.stream) {
        pw_thread_loop_destroy(cap.loop);
        cap.loop = NULL;
        return;
    }

    uint8_t buffer[1024];
    struct spa_pod_builder pod = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    struct spa_audio_info_raw info = {
        .format = SPA_AUDIO_FORMAT_F32,
        .rate = 48000,
        .channels = 2,
    };
    const struct spa_pod *params[1] = {spa_format_audio_raw_build(&pod, SPA_PARAM_EnumFormat, &info)};

    if (pw_stream_connect(cap.stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                          PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS,
                          params, 1) < 0) {
        pw_stream_destroy(cap.stream);
        pw_thread_loop_destroy(cap.loop);
        cap.stream = NULL;
        cap.loop = NULL;
        return;
    }
    if (pw_thread_loop_start(cap.loop) < 0) {
        pw_stream_destroy(cap.stream);
        pw_thread_loop_destroy(cap.loop);
        cap.stream = NULL;
        cap.loop = NULL;
        return;
    }
    cap.running = true;
}

void vis_audio_stop(void)
{
    if (!cap.running)
        return;
    pw_thread_loop_stop(cap.loop);
    pw_stream_destroy(cap.stream);
    pw_thread_loop_destroy(cap.loop);
    cap.stream = NULL;
    cap.loop = NULL;
    cap.running = false;
}

void vis_audio_read(float *left, float *right, int count)
{
    if (!cap.running || count <= 0) {
        memset(left, 0, (size_t)count * sizeof(float));
        memset(right, 0, (size_t)count * sizeof(float));
        return;
    }
    uint32_t w = (uint32_t)g_atomic_int_get((int *)&cap.write_pos);
    int start = (int)w - count;
    for (int i = 0; i < count; i++) {
        uint32_t idx = (uint32_t)(start + i) & (RING_SIZE - 1);
        left[i] = cap.left[idx];
        right[i] = cap.right[idx];
    }
}
#endif

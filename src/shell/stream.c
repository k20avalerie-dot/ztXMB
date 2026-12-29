#include "stream.h"
#include <errno.h>
#include <glib-unix.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define LINE_MAX_BYTES (1 << 20)

struct Stream {
    GPid pid;
    int out, in, status;
    unsigned out_source, in_source;
    GString *buf;
    bool skip;        /* the rest of a line that is too long */
    char *input;
    size_t sent, input_len;
    bool dropped;
    StreamLine line;
    StreamDone done;
    void *user;
};

/* Whole lines go to the owner; what is left waits for more. */
static void feed(Stream *s, const char *data, size_t n)
{
    while (n && !s->dropped) {
        const char *nl = memchr(data, '\n', n);
        size_t part = nl ? (size_t)(nl - data) : n;
        if (!s->skip)
            g_string_append_len(s->buf, data, part);
        if (s->buf->len > LINE_MAX_BYTES) {
            s->skip = true;
            g_string_truncate(s->buf, 0);
        }
        if (nl) {
            if (!s->skip && s->buf->len && s->line)
                s->line(s->buf->str, s->user);
            s->skip = false;
            g_string_truncate(s->buf, 0);
            part++;
        }
        data += part;
        n -= part;
    }
}

/* False at the end of the output. */
static bool read_some(Stream *s)
{
    char buf[16384];
    errno = 0;
    ssize_t n = read(s->out, buf, sizeof buf);
    if (n > 0)
        feed(s, buf, n);
    return n > 0 || (n < 0 && errno == EINTR);
}

static gboolean out_ready(int fd, GIOCondition cond, void *user)
{
    (void)fd, (void)cond;
    Stream *s = user;
    if (read_some(s) || errno == EAGAIN)
        return G_SOURCE_CONTINUE;
    s->out_source = 0;
    return G_SOURCE_REMOVE;
}

static void close_input(Stream *s)
{
    if (s->in_source)
        g_source_remove(s->in_source);
    s->in_source = 0;
    if (s->in >= 0)
        close(s->in);
    s->in = -1;
}

static gboolean in_ready(int fd, GIOCondition cond, void *user)
{
    (void)cond;
    Stream *s = user;
    ssize_t n = write(fd, s->input + s->sent, s->input_len - s->sent);
    if (n > 0)
        s->sent += n;
    if ((n < 0 && errno != EAGAIN && errno != EINTR) || s->sent >= s->input_len) {
        s->in_source = 0; /* this one is removed by the return value */
        close_input(s);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void exited(GPid pid, int status, void *user)
{
    Stream *s = user;
    g_spawn_close_pid(pid);
    /* What it still wrote is in the pipe. A grandchild may keep that open, so
     * its end is not waited for. */
    if (s->out_source) {
        while (read_some(s))
            ;
        g_source_remove(s->out_source);
    }
    close(s->out);
    close_input(s);
    if (s->buf->len && !s->skip && !s->dropped && s->line)
        s->line(s->buf->str, s->user);
    if (!s->dropped && s->done)
        s->done(WIFEXITED(status) && WEXITSTATUS(status) == 0, s->user);
    g_string_free(s->buf, TRUE);
    g_free(s->input);
    g_free(s);
}

/* Between fork and exec: system calls only. */
static void go_low(gpointer unused)
{
    (void)unused;
    setpriority(PRIO_PROCESS, 0, 19);
#ifdef __linux__
    syscall(SYS_ioprio_set, 1 /* this process */, 0, 3 << 13 /* idle class */);
#endif
}

Stream *stream_start(const char *const *argv, StreamFlags flags, const char *input, StreamLine line,
                     StreamDone done, void *user)
{
    Stream *s = g_new0(Stream, 1);
    bool pipe = input || flags & STREAM_HOLD;
    GError *err = NULL;
    s->in = -1;
    char **env = g_environ_setenv(g_get_environ(), "LC_ALL", "C.UTF-8", TRUE);
    bool ok = g_spawn_async_with_pipes(NULL, (char **)argv, env, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                                       flags & STREAM_LOW ? go_low : NULL, NULL, &s->pid, pipe ? &s->in : NULL,
                                       &s->out, NULL, &err);
    g_strfreev(env);
    if (!ok) {
        g_printerr("%s: %s\n", argv[0], err->message);
        g_error_free(err);
        g_free(s);
        return NULL;
    }
    s->buf = g_string_new(NULL);
    s->line = line;
    s->done = done;
    s->user = user;
    g_unix_set_fd_nonblocking(s->out, TRUE, NULL);
    s->out_source = g_unix_fd_add(s->out, G_IO_IN | G_IO_HUP | G_IO_ERR, out_ready, s);
    if (input && *input) {
        s->input = g_strdup(input);
        s->input_len = strlen(input);
        g_unix_set_fd_nonblocking(s->in, TRUE, NULL);
        s->in_source = g_unix_fd_add(s->in, G_IO_OUT | G_IO_HUP | G_IO_ERR, in_ready, s);
    } else if (input) {
        close_input(s);
    }
    g_child_watch_add(s->pid, exited, s);
    return s;
}

void stream_term(Stream *s) { kill(s->pid, SIGTERM); }

void stream_drop(Stream *s)
{
    if (!s)
        return;
    s->dropped = true;
    close_input(s);
    stream_term(s);
}

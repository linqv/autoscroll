#include "ui.h"

#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#define UI_MAX_CLIENTS 16

static int g_server_fd = -1;
static int g_clients[UI_MAX_CLIENTS];
static char g_socket_path[PATH_MAX];
static char g_last_msg[128];
static long long g_cursor_x = 0;
static long long g_cursor_y = 0;

static const char *state_name(enum scroll_state state)
{
    switch (state) {
    case SCROLL_IDLE: return "idle";
    case SCROLL_ARMED: return "armed";
    case SCROLL_SCROLLING: return "scrolling";
    }
    return "unknown";
}

static void init_client_slots(void)
{
    for (int i = 0; i < UI_MAX_CLIENTS; i++)
        g_clients[i] = -1;
}

static void close_client_slot(int i)
{
    if (i < 0 || i >= UI_MAX_CLIENTS)
        return;
    if (g_clients[i] >= 0) {
        close(g_clients[i]);
        g_clients[i] = -1;
    }
}

static void close_all_clients(void)
{
    for (int i = 0; i < UI_MAX_CLIENTS; i++)
        close_client_slot(i);
}

static void write_state_file(enum scroll_state state)
{
    const char *name = state_name(state);

    int fd = open("/tmp/autoscroll-state", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        (void)write(fd, name, strlen(name));
        (void)write(fd, "\n", 1);
        close(fd);
    }

    char path[128];
    snprintf(path, sizeof(path), "/tmp/autoscroll-state-%u", (unsigned)getuid());
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        (void)write(fd, name, strlen(name));
        (void)write(fd, "\n", 1);
        close(fd);
    }
}

static int make_socket_path(char *out, size_t out_sz)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0] == '/') {
        if (snprintf(out, out_sz, "%s/autoscroll.sock", runtime) >= (int)out_sz)
            return -1;
        return 0;
    }

    uid_t uid = getuid();
    if (snprintf(out, out_sz, "/run/user/%u/autoscroll.sock", (unsigned)uid) >= (int)out_sz)
        return -1;

    return 0;
}

static void accept_pending_clients(void)
{
    if (g_server_fd < 0)
        return;

    for (;;) {
        int fd = accept4(g_server_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            if (errno != EINTR)
                LOG_WARN("ui accept failed: %s", strerror(errno));
            break;
        }

        int slot = -1;
        for (int i = 0; i < UI_MAX_CLIENTS; i++) {
            if (g_clients[i] < 0) {
                slot = i;
                break;
            }
        }

        if (slot < 0) {
            LOG_WARN("ui client dropped: too many clients");
            close(fd);
            continue;
        }

        g_clients[slot] = fd;
        if (g_last_msg[0] != '\0') {
            ssize_t n = send(fd, g_last_msg, strlen(g_last_msg), MSG_NOSIGNAL);
            if (n < 0) {
                close_client_slot(slot);
                continue;
            }
        }
    }
}

static void broadcast_line(const char *line)
{
    if (!line)
        return;

    accept_pending_clients();

    for (int i = 0; i < UI_MAX_CLIENTS; i++) {
        if (g_clients[i] < 0)
            continue;

        ssize_t n = send(g_clients[i], line, strlen(line), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK)
                close_client_slot(i);
        }
    }
}

static int clamp_ll_to_i32(long long v)
{
    if (v > (long long)INT_MAX)
        return INT_MAX;
    if (v < (long long)INT_MIN)
        return INT_MIN;
    return (int)v;
}

static void publish_state_internal(enum scroll_state state, int offset_x, int offset_y)
{
    write_state_file(state);

    int cx = clamp_ll_to_i32(g_cursor_x);
    int cy = clamp_ll_to_i32(g_cursor_y);
    snprintf(g_last_msg, sizeof(g_last_msg), "%s %d %d %d %d\n",
             state_name(state), offset_x, offset_y, cx, cy);
    broadcast_line(g_last_msg);
}

int ui_init(void)
{
    init_client_slots();
    g_last_msg[0] = '\0';
    g_socket_path[0] = '\0';

    char path[PATH_MAX];
    if (make_socket_path(path, sizeof(path)) < 0) {
        LOG_WARN("ui socket path is too long, socket UI disabled");
        publish_state_internal(SCROLL_IDLE, 0, 0);
        return -1;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        LOG_WARN("ui socket disabled (socket): %s", strerror(errno));
        publish_state_internal(SCROLL_IDLE, 0, 0);
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        LOG_WARN("ui socket path too long for AF_UNIX: %s", path);
        close(fd);
        publish_state_internal(SCROLL_IDLE, 0, 0);
        return -1;
    }
    memcpy(addr.sun_path, path, strlen(path) + 1);

    unlink(path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        LOG_WARN("ui socket disabled (bind %s): %s", path, strerror(errno));
        close(fd);
        publish_state_internal(SCROLL_IDLE, 0, 0);
        return -1;
    }

    if (chmod(path, 0600) < 0)
        LOG_WARN("ui socket chmod failed (%s): %s", path, strerror(errno));

    if (listen(fd, UI_MAX_CLIENTS) < 0) {
        LOG_WARN("ui socket disabled (listen): %s", strerror(errno));
        close(fd);
        unlink(path);
        publish_state_internal(SCROLL_IDLE, 0, 0);
        return -1;
    }

    g_server_fd = fd;
    snprintf(g_socket_path, sizeof(g_socket_path), "%s", path);
    LOG_INFO("ui socket ready: %s", g_socket_path);

    publish_state_internal(SCROLL_IDLE, 0, 0);
    return g_server_fd;
}

int ui_server_fd(void)
{
    return g_server_fd;
}

void ui_on_server_readable(void)
{
    accept_pending_clients();
}

void ui_on_input_event(const struct input_event *ev)
{
    if (!ev || ev->type != EV_REL)
        return;

    if (ev->code == REL_X) {
        g_cursor_x += (long long)ev->value;
        if (g_cursor_x > (long long)INT_MAX)
            g_cursor_x = INT_MAX;
        else if (g_cursor_x < (long long)INT_MIN)
            g_cursor_x = INT_MIN;
    } else if (ev->code == REL_Y) {
        g_cursor_y += (long long)ev->value;
        if (g_cursor_y > (long long)INT_MAX)
            g_cursor_y = INT_MAX;
        else if (g_cursor_y < (long long)INT_MIN)
            g_cursor_y = INT_MIN;
    }
}

void ui_notify_state(const struct scroll_ctx *ctx)
{
    if (!ctx)
        return;

    publish_state_internal(ctx->state, ctx->offset_x, ctx->offset_y);
}

void ui_notify_transition(const struct scroll_ctx *ctx,
                          enum scroll_state from,
                          enum scroll_state to)
{
    if (from == to)
        return;

    if (ctx)
        ui_notify_state(ctx);
    else
        publish_state_internal(to, 0, 0);
}

void ui_shutdown(void)
{
    publish_state_internal(SCROLL_IDLE, 0, 0);

    close_all_clients();

    if (g_server_fd >= 0) {
        close(g_server_fd);
        g_server_fd = -1;
    }

    if (g_socket_path[0] != '\0') {
        unlink(g_socket_path);
        g_socket_path[0] = '\0';
    }
}

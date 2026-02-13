#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/Xfixes.h>

enum ui_mode {
    UI_IDLE,
    UI_ARMED,
    UI_SCROLLING,
};

struct ui_client {
    Display *dpy;
    int screen;
    int screen_w;
    int screen_h;
    Window root;
    Window win;
    GC gc;

    bool has_shape;
    bool has_xfixes;
    bool cursor_hidden;

    unsigned long bg_pixel;
    unsigned long fg_pixel;

    int win_x;
    int win_y;
    bool mapped;
    enum ui_mode mode;

    int sock_fd;
    char pending[1024];
    size_t pending_len;
    long long reconnect_after_ms;
};

#define WIN_W 34
#define WIN_H 34

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)ts.tv_nsec / 1000000LL;
}

static int clamp_i(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static int make_socket_path(char *out, size_t out_sz)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0] == '/') {
        if (snprintf(out, out_sz, "%s/autoscroll.sock", runtime) >= (int)out_sz)
            return -1;
        return 0;
    }

    if (snprintf(out, out_sz, "/run/user/%u/autoscroll.sock", (unsigned)getuid()) >= (int)out_sz)
        return -1;

    return 0;
}

static void draw_cursor_shape(Display *dpy, Drawable dr, GC gc)
{
    /* Simple cursor polygon (arrow) + small stem, centered in window. */
    XPoint poly[] = {
        {8, 4},
        {8, 26},
        {13, 21},
        {18, 30},
        {21, 29},
        {16, 20},
        {26, 20},
    };

    XFillPolygon(dpy, dr, gc, poly, (int)(sizeof(poly) / sizeof(poly[0])),
                 Nonconvex, CoordModeOrigin);
}

static void apply_shape(struct ui_client *ui)
{
    if (!ui->has_shape)
        return;

    Pixmap shape = XCreatePixmap(ui->dpy, ui->win, WIN_W, WIN_H, 1);
    GC shape_gc = XCreateGC(ui->dpy, shape, 0, NULL);

    XSetForeground(ui->dpy, shape_gc, 0);
    XFillRectangle(ui->dpy, shape, shape_gc, 0, 0, WIN_W, WIN_H);

    XSetForeground(ui->dpy, shape_gc, 1);
    draw_cursor_shape(ui->dpy, shape, shape_gc);

    XShapeCombineMask(ui->dpy, ui->win, ShapeBounding, 0, 0, shape, ShapeSet);

    /* Input transparent to avoid interaction impact. */
    Pixmap input = XCreatePixmap(ui->dpy, ui->win, WIN_W, WIN_H, 1);
    XSetForeground(ui->dpy, shape_gc, 0);
    XFillRectangle(ui->dpy, input, shape_gc, 0, 0, WIN_W, WIN_H);
    XShapeCombineMask(ui->dpy, ui->win, ShapeInput, 0, 0, input, ShapeSet);

    XFreePixmap(ui->dpy, input);
    XFreePixmap(ui->dpy, shape);
    XFreeGC(ui->dpy, shape_gc);
}

static void draw_indicator(struct ui_client *ui)
{
    apply_shape(ui);

    XSetForeground(ui->dpy, ui->gc, ui->bg_pixel);
    XFillRectangle(ui->dpy, ui->win, ui->gc, 0, 0, WIN_W, WIN_H);

    XSetForeground(ui->dpy, ui->gc, ui->fg_pixel);
    draw_cursor_shape(ui->dpy, ui->win, ui->gc);
    XFlush(ui->dpy);
}

static void hide_system_cursor_if_needed(struct ui_client *ui)
{
    if (!ui->has_xfixes || ui->cursor_hidden)
        return;

    XFixesHideCursor(ui->dpy, ui->root);
    ui->cursor_hidden = true;
    XFlush(ui->dpy);
}

static void show_system_cursor_if_needed(struct ui_client *ui)
{
    if (!ui->has_xfixes || !ui->cursor_hidden)
        return;

    XFixesShowCursor(ui->dpy, ui->root);
    ui->cursor_hidden = false;
    XFlush(ui->dpy);
}

static void map_if_needed(struct ui_client *ui)
{
    if (ui->mapped)
        return;

    XMoveWindow(ui->dpy, ui->win, ui->win_x, ui->win_y);
    XMapRaised(ui->dpy, ui->win);
    ui->mapped = true;
    hide_system_cursor_if_needed(ui);
}

static void unmap_if_needed(struct ui_client *ui)
{
    if (!ui->mapped)
        return;

    XUnmapWindow(ui->dpy, ui->win);
    ui->mapped = false;
    show_system_cursor_if_needed(ui);
}

static void close_socket(struct ui_client *ui)
{
    if (ui->sock_fd >= 0) {
        close(ui->sock_fd);
        ui->sock_fd = -1;
    }

    ui->pending_len = 0;
    ui->mode = UI_IDLE;
    unmap_if_needed(ui);
}

static bool connect_socket(struct ui_client *ui)
{
    char path[108];
    if (make_socket_path(path, sizeof(path)) < 0)
        return false;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;

    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return false;
    }
    memcpy(addr.sun_path, path, strlen(path) + 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return false;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    ui->sock_fd = fd;
    ui->pending_len = 0;
    return true;
}

static bool ui_x11_init(struct ui_client *ui)
{
    ui->dpy = XOpenDisplay(NULL);
    if (!ui->dpy)
        return false;

    ui->screen = DefaultScreen(ui->dpy);
    ui->root = RootWindow(ui->dpy, ui->screen);
    ui->screen_w = DisplayWidth(ui->dpy, ui->screen);
    ui->screen_h = DisplayHeight(ui->dpy, ui->screen);

    int shape_event = 0;
    int shape_error = 0;
    ui->has_shape = XShapeQueryExtension(ui->dpy, &shape_event, &shape_error);

    int xfixes_event = 0;
    int xfixes_error = 0;
    ui->has_xfixes = XFixesQueryExtension(ui->dpy, &xfixes_event, &xfixes_error);

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.override_redirect = True;
    attrs.background_pixel = BlackPixel(ui->dpy, ui->screen);
    attrs.border_pixel = BlackPixel(ui->dpy, ui->screen);
    attrs.event_mask = ExposureMask;

    ui->win = XCreateWindow(ui->dpy,
                            ui->root,
                            0,
                            0,
                            WIN_W,
                            WIN_H,
                            0,
                            CopyFromParent,
                            InputOutput,
                            CopyFromParent,
                            CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
                            &attrs);

    ui->gc = XCreateGC(ui->dpy, ui->win, 0, NULL);
    ui->bg_pixel = BlackPixel(ui->dpy, ui->screen);
    ui->fg_pixel = 0xc9ecff;

    ui->win_x = clamp_i((ui->screen_w - WIN_W) / 2, 0, ui->screen_w - WIN_W);
    ui->win_y = clamp_i((ui->screen_h - WIN_H) / 2, 0, ui->screen_h - WIN_H);

    ui->mapped = false;
    ui->cursor_hidden = false;
    ui->mode = UI_IDLE;

    return true;
}

static void ui_x11_shutdown(struct ui_client *ui)
{
    if (!ui->dpy)
        return;

    show_system_cursor_if_needed(ui);

    if (ui->gc)
        XFreeGC(ui->dpy, ui->gc);
    if (ui->win)
        XDestroyWindow(ui->dpy, ui->win);

    XCloseDisplay(ui->dpy);
    ui->dpy = NULL;
    ui->win = 0;
    ui->gc = 0;
}

static void apply_state(struct ui_client *ui, const char *mode)
{
    if (strcmp(mode, "idle") == 0) {
        ui->mode = UI_IDLE;
        unmap_if_needed(ui);
        return;
    }

    if (strcmp(mode, "armed") == 0)
        ui->mode = UI_ARMED;
    else
        ui->mode = UI_SCROLLING;

    map_if_needed(ui);
    draw_indicator(ui);
}

static void handle_line(struct ui_client *ui, const char *line)
{
    char mode[24] = {0};
    int offset_x = 0;
    int offset_y = 0;

    int n = sscanf(line, "%23s %d %d", mode, &offset_x, &offset_y);
    (void)offset_x;
    (void)offset_y;

    if (n >= 1)
        apply_state(ui, mode);
}

static void consume_pending(struct ui_client *ui)
{
    while (ui->pending_len > 0) {
        char *nl = memchr(ui->pending, '\n', ui->pending_len);
        if (!nl)
            return;

        size_t line_len = (size_t)(nl - ui->pending);
        char line[256];
        if (line_len >= sizeof(line))
            line_len = sizeof(line) - 1;

        memcpy(line, ui->pending, line_len);
        line[line_len] = '\0';

        size_t consumed = line_len + 1;
        memmove(ui->pending, ui->pending + consumed, ui->pending_len - consumed);
        ui->pending_len -= consumed;

        if (line_len > 0)
            handle_line(ui, line);
    }
}

static void read_socket(struct ui_client *ui)
{
    if (ui->sock_fd < 0)
        return;

    for (;;) {
        char buf[256];
        ssize_t n = read(ui->sock_fd, buf, sizeof(buf));
        if (n == 0) {
            close_socket(ui);
            ui->reconnect_after_ms = now_ms() + 1000;
            return;
        }

        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return;
            close_socket(ui);
            ui->reconnect_after_ms = now_ms() + 1000;
            return;
        }

        if (ui->pending_len + (size_t)n >= sizeof(ui->pending))
            ui->pending_len = 0;

        memcpy(ui->pending + ui->pending_len, buf, (size_t)n);
        ui->pending_len += (size_t)n;
        consume_pending(ui);
    }
}

static void handle_x11_events(struct ui_client *ui)
{
    while (XPending(ui->dpy) > 0) {
        XEvent ev;
        XNextEvent(ui->dpy, &ev);
        if (ev.type == Expose && ui->mapped)
            draw_indicator(ui);
    }
}

int main(void)
{
    struct ui_client ui;
    memset(&ui, 0, sizeof(ui));
    ui.sock_fd = -1;
    ui.reconnect_after_ms = 0;

    if (!ui_x11_init(&ui)) {
        fprintf(stderr, "autoscroll-ui: failed to init X11 display\n");
        return 1;
    }

    (void)connect_socket(&ui);

    for (;;) {
        if (ui.sock_fd < 0 && now_ms() >= ui.reconnect_after_ms) {
            if (!connect_socket(&ui))
                ui.reconnect_after_ms = now_ms() + 1000;
        }

        struct pollfd fds[2];
        nfds_t nfds = 0;

        fds[nfds].fd = ConnectionNumber(ui.dpy);
        fds[nfds].events = POLLIN;
        nfds++;

        if (ui.sock_fd >= 0) {
            fds[nfds].fd = ui.sock_fd;
            fds[nfds].events = POLLIN;
            nfds++;
        }

        int rc = poll(fds, nfds, 50);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        if (ui.sock_fd >= 0 && nfds > 1 && (fds[1].revents & (POLLIN | POLLHUP | POLLERR)))
            read_socket(&ui);

        if (fds[0].revents & POLLIN)
            handle_x11_events(&ui);
    }

    close_socket(&ui);
    ui_x11_shutdown(&ui);
    return 0;
}

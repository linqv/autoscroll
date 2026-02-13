#include "config.h"
#include "device.h"
#include "evloop.h"
#include "log.h"
#include "passthrough.h"
#include "scroll.h"
#include "ui.h"

#include <errno.h>
#include <getopt.h>
#include <linux/input.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [OPTIONS]\n"
        "  -c, --config PATH   Config file path\n"
        "  -d, --device PATH   Device path override\n"
        "  -v, --verbose       Increase verbosity (repeat for more)\n"
        "  -D, --daemonize     Run as daemon\n"
        "  -h, --help          Show this help\n",
        prog);
}

/* crash handler: minimal signal handler for SIGSEGV/SIGABRT */
static struct device *g_dev_ptr;

static void crash_handler(int sig)
{
    if (g_dev_ptr)
        device_ungrab(g_dev_ptr);
    /* re-raise to get default behavior (core dump etc.) */
    signal(sig, SIG_DFL);
    raise(sig);
}

static void handle_timer_tick(struct scroll_ctx *sctx, int uinput_fd,
                              int timer_fd)
{
    uint64_t expirations;
    (void)read(timer_fd, &expirations, sizeof(expirations));

    struct scroll_output out = scroll_tick(sctx);

    if (out.wheel_hires == 0 && out.hwheel_hires == 0)
        return;

    if (out.wheel_hires != 0)
        pt_emit(uinput_fd, EV_REL, REL_WHEEL_HI_RES, out.wheel_hires);
    if (out.hwheel_hires != 0)
        pt_emit(uinput_fd, EV_REL, REL_HWHEEL_HI_RES, out.hwheel_hires);
    if (out.wheel_legacy != 0)
        pt_emit(uinput_fd, EV_REL, REL_WHEEL, out.wheel_legacy);
    if (out.hwheel_legacy != 0)
        pt_emit(uinput_fd, EV_REL, REL_HWHEEL, out.hwheel_legacy);

    pt_syn(uinput_fd);
}

static void handle_evdev_input(struct scroll_ctx *sctx, struct evloop *loop,
                               struct device *dev, const struct config *cfg)
{
    struct input_event evs[64];
    ssize_t n = read(dev->evdev_fd, evs, sizeof(evs));
    if (n <= 0)
        return;

    int count = (int)(n / (ssize_t)sizeof(struct input_event));
    for (int i = 0; i < count; i++) {
        bool rel_motion = (evs[i].type == EV_REL &&
                           (evs[i].code == REL_X || evs[i].code == REL_Y));
        ui_on_input_event(&evs[i]);

        enum scroll_state prev_state = sctx->state;
        int prev_offset_x = sctx->offset_x;
        int prev_offset_y = sctx->offset_y;
        enum pt_action act = passthrough_process(sctx, &evs[i],
                                                 cfg->exit_on_click,
                                                 cfg->suppress_middle_click);
        switch (act) {
        case PT_PASSTHROUGH:
            pt_emit(dev->uinput_fd, evs[i].type, evs[i].code, evs[i].value);
            break;
        case PT_SWALLOW:
            break;
        case PT_ARM_TIMER:
            evloop_arm_timer(loop, cfg->tick_rate);
            break;
        case PT_DISARM_TIMER:
            evloop_disarm_timer(loop);
            break;
        case PT_REPLAY_CLICK:
            /* replay buffered middle click: press + syn + release + syn */
            pt_emit(dev->uinput_fd, EV_KEY, BTN_MIDDLE, 1);
            pt_syn(dev->uinput_fd);
            pt_emit(dev->uinput_fd, EV_KEY, BTN_MIDDLE, 0);
            pt_syn(dev->uinput_fd);
            evloop_disarm_timer(loop);
            break;
        }

        ui_notify_transition(sctx, prev_state, sctx->state);

        if (prev_state == sctx->state &&
            (prev_offset_x != sctx->offset_x ||
             prev_offset_y != sctx->offset_y ||
             rel_motion) &&
            sctx->state != SCROLL_IDLE) {
            ui_notify_state(sctx);
        }
    }
}

int main(int argc, char *argv[])
{
    const char *config_path = NULL;
    const char *device_path = NULL;
    int verbose = LOG_INFO;
    bool daemonize = false;

    static struct option long_opts[] = {
        {"config",    required_argument, NULL, 'c'},
        {"device",    required_argument, NULL, 'd'},
        {"verbose",   no_argument,       NULL, 'v'},
        {"daemonize", no_argument,       NULL, 'D'},
        {"help",      no_argument,       NULL, 'h'},
        {NULL, 0, NULL, 0},
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "c:d:vDh", long_opts, NULL)) != -1) {
        switch (opt) {
        case 'c': config_path = optarg; break;
        case 'd': device_path = optarg; break;
        case 'v': verbose++;            break;
        case 'D': daemonize = true;     break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 1;
        }
    }

    log_init(daemonize, verbose);

    if (daemonize && daemon(0, 0) < 0) {
        LOG_ERR("daemon: %s", strerror(errno));
        return 1;
    }

    struct config cfg;
    config_defaults(&cfg);
    if (config_path)
        config_load(&cfg, config_path);
    else {
        /* try default path */
        const char *home = getenv("HOME");
        if (home) {
            char path[512];
            snprintf(path, sizeof(path),
                     "%s/.config/autoscroll/autoscroll.toml", home);
            config_load(&cfg, path);
        }
    }

    if (device_path)
        snprintf(cfg.device_path, sizeof(cfg.device_path), "%s", device_path);

    int ui_fd = ui_init();

    /* init device */
    struct device dev;
    if (device_open(&dev, cfg.device_name, cfg.device_path) < 0)
        return 1;

    /* init event loop */
    struct evloop loop;
    if (evloop_init(&loop) < 0) {
        device_close(&dev);
        return 1;
    }

    if (evloop_add_fd(&loop, dev.evdev_fd) < 0) {
        evloop_close(&loop);
        device_close(&dev);
        return 1;
    }

    if (ui_fd >= 0 && evloop_add_fd(&loop, ui_fd) < 0)
        LOG_WARN("ui socket fd not registered in epoll; ui client accept may lag");

    /* GRAB last, after everything is ready */
    if (device_grab(&dev) < 0) {
        evloop_close(&loop);
        device_close(&dev);
        return 1;
    }

    /* install crash handler */
    g_dev_ptr = &dev;
    struct sigaction sa = { .sa_handler = crash_handler };
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);

    /* init scroll context */
    struct scroll_ctx sctx;
    scroll_init(&sctx, &cfg);

    LOG_INFO("autoscroll started, device=%s", dev.name);

    /* main loop */
    struct epoll_event events[8];
    bool running = true;

    while (running) {
        int n = evloop_wait(&loop, events, 8);
        if (n < 0) {
            LOG_ERR("epoll_wait: %s", strerror(errno));
            break;
        }

        for (int i = 0; i < n; i++) {
            int fd = events[i].data.fd;

            if (fd == loop.signal_fd) {
                struct signalfd_siginfo si;
                (void)read(fd, &si, sizeof(si));
                LOG_INFO("received signal %d, shutting down", si.ssi_signo);
                running = false;
                break;
            }

            if (fd == loop.timer_fd) {
                handle_timer_tick(&sctx, dev.uinput_fd, loop.timer_fd);
                continue;
            }

            if (fd == dev.evdev_fd) {
                handle_evdev_input(&sctx, &loop, &dev, &cfg);
                continue;
            }

            if (fd == ui_server_fd()) {
                ui_on_server_readable();
                continue;
            }
        }
    }

    /* cleanup */
    evloop_disarm_timer(&loop);
    device_close(&dev);
    evloop_close(&loop);
    ui_shutdown();
    log_cleanup();

    return 0;
}

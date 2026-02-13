#include "evloop.h"
#include "log.h"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

int evloop_init(struct evloop *loop)
{
    memset(loop, 0, sizeof(*loop));
    loop->epoll_fd   = -1;
    loop->timer_fd   = -1;
    loop->signal_fd  = -1;
    loop->inotify_fd = -1;

    loop->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (loop->epoll_fd < 0) {
        LOG_ERR("epoll_create1: %s", strerror(errno));
        return -1;
    }

    loop->timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (loop->timer_fd < 0) {
        LOG_ERR("timerfd_create: %s", strerror(errno));
        return -1;
    }

    /* block signals and create signalfd */
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGHUP);
    sigaddset(&mask, SIGQUIT);
    sigprocmask(SIG_BLOCK, &mask, NULL);

    loop->signal_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (loop->signal_fd < 0) {
        LOG_ERR("signalfd: %s", strerror(errno));
        return -1;
    }

    /* register timer and signal fds with epoll */
    if (evloop_add_fd(loop, loop->timer_fd) < 0 ||
        evloop_add_fd(loop, loop->signal_fd) < 0)
        return -1;

    return 0;
}

int evloop_add_fd(struct evloop *loop, int fd)
{
    struct epoll_event ev = {
        .events = EPOLLIN,
        .data.fd = fd,
    };
    if (epoll_ctl(loop->epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
        LOG_ERR("epoll_ctl ADD fd=%d: %s", fd, strerror(errno));
        return -1;
    }
    return 0;
}

int evloop_arm_timer(struct evloop *loop, int hz)
{
    long ns = 1000000000L / hz;
    struct itimerspec its = {
        .it_interval = { .tv_sec = 0, .tv_nsec = ns },
        .it_value    = { .tv_sec = 0, .tv_nsec = ns },
    };
    if (timerfd_settime(loop->timer_fd, 0, &its, NULL) < 0) {
        LOG_ERR("timerfd_settime arm: %s", strerror(errno));
        return -1;
    }
    loop->timer_armed = true;
    LOG_DBG("timer armed at %d Hz", hz);
    return 0;
}

int evloop_disarm_timer(struct evloop *loop)
{
    struct itimerspec its = {0};
    if (timerfd_settime(loop->timer_fd, 0, &its, NULL) < 0) {
        LOG_ERR("timerfd_settime disarm: %s", strerror(errno));
        return -1;
    }
    loop->timer_armed = false;
    LOG_DBG("timer disarmed");
    return 0;
}

int evloop_wait(struct evloop *loop, struct epoll_event *events,
                int max_events)
{
    int n = epoll_wait(loop->epoll_fd, events, max_events, -1);
    if (n < 0 && errno == EINTR)
        return 0;
    return n;
}

void evloop_close(struct evloop *loop)
{
    if (loop->timer_fd >= 0)  { close(loop->timer_fd);  loop->timer_fd = -1; }
    if (loop->signal_fd >= 0) { close(loop->signal_fd); loop->signal_fd = -1; }
    if (loop->inotify_fd >= 0){ close(loop->inotify_fd);loop->inotify_fd = -1; }
    if (loop->epoll_fd >= 0)  { close(loop->epoll_fd);  loop->epoll_fd = -1; }
}

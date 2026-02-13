#ifndef EVLOOP_H
#define EVLOOP_H

#include <stdbool.h>
#include <sys/epoll.h>

struct evloop {
    int epoll_fd;
    int timer_fd;
    int signal_fd;
    int inotify_fd;
    bool timer_armed;
};

int  evloop_init(struct evloop *loop);
int  evloop_add_fd(struct evloop *loop, int fd);
int  evloop_arm_timer(struct evloop *loop, int hz);
int  evloop_disarm_timer(struct evloop *loop);
void evloop_close(struct evloop *loop);

/* returns number of ready fds, fills events array */
int  evloop_wait(struct evloop *loop, struct epoll_event *events,
                 int max_events);

#endif

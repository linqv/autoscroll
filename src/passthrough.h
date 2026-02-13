#ifndef PASSTHROUGH_H
#define PASSTHROUGH_H

#include "scroll.h"
#include <linux/input.h>
#include <stdbool.h>

/* action to take after processing an event */
enum pt_action {
    PT_PASSTHROUGH,   /* write event to uinput as-is */
    PT_SWALLOW,       /* do not forward */
    PT_ARM_TIMER,     /* entered SCROLLING, caller should arm timerfd */
    PT_DISARM_TIMER,  /* left SCROLLING, caller should disarm timerfd */
    PT_REPLAY_CLICK,  /* replay buffered middle click then disarm */
};

enum pt_action passthrough_process(struct scroll_ctx *ctx,
                                   const struct input_event *ev,
                                   bool exit_on_click,
                                   bool suppress_middle_click);

/* write a single input event to uinput fd */
int pt_emit(int uinput_fd, int type, int code, int value);
int pt_syn(int uinput_fd);

#endif

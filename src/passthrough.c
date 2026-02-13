#include "passthrough.h"
#include "log.h"

#include <linux/uinput.h>
#include <string.h>
#include <unistd.h>

int pt_emit(int uinput_fd, int type, int code, int value)
{
    struct input_event ev = {
        .type  = (unsigned short)type,
        .code  = (unsigned short)code,
        .value = value,
    };
    return (int)write(uinput_fd, &ev, sizeof(ev));
}

int pt_syn(int uinput_fd)
{
    return pt_emit(uinput_fd, EV_SYN, SYN_REPORT, 0);
}

enum pt_action passthrough_process(struct scroll_ctx *ctx,
                                   const struct input_event *ev,
                                   bool exit_on_click,
                                   bool suppress_middle_click)
{
    /* always pass through SYN events */
    if (ev->type == EV_SYN)
        return PT_PASSTHROUGH;

    switch (ctx->state) {
    case SCROLL_IDLE:
        /* middle click toggles standby on */
        if (ev->type == EV_KEY && ev->code == BTN_MIDDLE && ev->value == 1) {
            ctx->state = SCROLL_ARMED;
            scroll_reset(ctx);
            LOG_INFO("state_from=IDLE state_to=ARMED reason=btn_middle_toggle_on");
            return PT_SWALLOW;
        }
        if (suppress_middle_click &&
            ev->type == EV_KEY && ev->code == BTN_MIDDLE && ev->value == 0) {
            return PT_SWALLOW;
        }
        return PT_PASSTHROUGH;

    case SCROLL_ARMED:
        /* middle click toggles standby off */
        if (ev->type == EV_KEY && ev->code == BTN_MIDDLE && ev->value == 1) {
            ctx->state = SCROLL_IDLE;
            scroll_reset(ctx);
            LOG_INFO("state_from=ARMED state_to=IDLE reason=btn_middle_toggle_off");
            return PT_DISARM_TIMER;
        }
        if (ev->type == EV_KEY && ev->code == BTN_MIDDLE && ev->value == 0) {
            if (suppress_middle_click)
                return PT_SWALLOW;
            ctx->state = SCROLL_IDLE;
            LOG_INFO("state_from=ARMED state_to=IDLE reason=btn_middle_release_no_move");
            return PT_REPLAY_CLICK;
        }
        /* mouse motion -> accumulate and check dead zone */
        if (ev->type == EV_REL &&
            (ev->code == REL_X || ev->code == REL_Y)) {
            int dx = (ev->code == REL_X) ? ev->value : 0;
            int dy = (ev->code == REL_Y) ? ev->value : 0;
            if (scroll_on_motion(ctx, dx, dy))
                return PT_ARM_TIMER;
            return PT_PASSTHROUGH; /* keep pointer movable in standby */
        }
        if (ev->type == EV_KEY && ev->value == 1 && exit_on_click) {
            ctx->state = SCROLL_IDLE;
            scroll_reset(ctx);
            LOG_INFO("state_from=ARMED state_to=IDLE reason=click");
            return PT_DISARM_TIMER;
        }
        return PT_PASSTHROUGH;

    case SCROLL_SCROLLING:
        /* any click exits scrolling */
        if (ev->type == EV_KEY && ev->value == 1) {
            if (ev->code == BTN_MIDDLE || exit_on_click) {
                ctx->state = SCROLL_IDLE;
                scroll_reset(ctx);
                LOG_INFO("state_from=SCROLLING state_to=IDLE reason=click");
                return PT_DISARM_TIMER;
            }
        }
        if (suppress_middle_click &&
            ev->type == EV_KEY && ev->code == BTN_MIDDLE && ev->value == 0) {
            return PT_SWALLOW;
        }
        /* keep collecting motion for speed and pass motion through so pointer
         * remains movable during autoscroll. */
        if (ev->type == EV_REL) {
            if (ev->code == REL_X)
                ctx->offset_x += ev->value;
            else if (ev->code == REL_Y)
                ctx->offset_y += ev->value;
            return PT_PASSTHROUGH;
        }
        /* swallow middle button events in scrolling */
        if (ev->type == EV_KEY && ev->code == BTN_MIDDLE)
            return PT_SWALLOW;
        return PT_PASSTHROUGH;
    }

    return PT_PASSTHROUGH;
}

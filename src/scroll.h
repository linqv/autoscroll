#ifndef SCROLL_H
#define SCROLL_H

#include "config.h"
#include <stdbool.h>

enum scroll_state {
    SCROLL_IDLE,
    SCROLL_ARMED,
    SCROLL_SCROLLING,
};

struct scroll_ctx {
    enum scroll_state state;
    const struct config *cfg;

    /* anchor point (position when middle button pressed) */
    int anchor_x;
    int anchor_y;

    /* current offset from anchor */
    int offset_x;
    int offset_y;

    /* locked axis: 0=none, 1=vertical, 2=horizontal */
    int locked_axis;

    /* hi-res to legacy accumulator */
    int accum_v;
    int accum_h;

    /* fractional hi-res accumulator for very low speeds */
    double hires_frac_v;
    double hires_frac_h;
};

void scroll_init(struct scroll_ctx *ctx, const struct config *cfg);
void scroll_reset(struct scroll_ctx *ctx);

/* returns true if state changed to SCROLLING (need to arm timerfd) */
bool scroll_on_motion(struct scroll_ctx *ctx, int dx, int dy);

/* compute scroll values for one tick; writes hi-res and legacy values */
struct scroll_output {
    int wheel_hires;
    int hwheel_hires;
    int wheel_legacy;
    int hwheel_legacy;
};

struct scroll_output scroll_tick(struct scroll_ctx *ctx);

#endif

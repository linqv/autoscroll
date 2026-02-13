#include "scroll.h"
#include "log.h"

#include <math.h>
#include <stdlib.h>

/* Safety limits to prevent runaway wheel injection when pointer is held at an edge. */
#define MAX_TRACKED_OFFSET      10000
#define MAX_EFFECTIVE_OFFSET    320.0
#define MAX_HIRES_PER_TICK      180
#define SPEED_GAIN              0.02

static int clamp_i(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static double clamp_d(double v, double lo, double hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

void scroll_init(struct scroll_ctx *ctx, const struct config *cfg)
{
    ctx->state = SCROLL_IDLE;
    ctx->cfg = cfg;
    scroll_reset(ctx);
}

void scroll_reset(struct scroll_ctx *ctx)
{
    ctx->anchor_x = 0;
    ctx->anchor_y = 0;
    ctx->offset_x = 0;
    ctx->offset_y = 0;
    ctx->locked_axis = 0;
    ctx->accum_v = 0;
    ctx->accum_h = 0;
    ctx->hires_frac_v = 0.0;
    ctx->hires_frac_h = 0.0;
}

bool scroll_on_motion(struct scroll_ctx *ctx, int dx, int dy)
{
    if (ctx->state != SCROLL_ARMED)
        return false;

    ctx->offset_x = clamp_i(ctx->offset_x + dx, -MAX_TRACKED_OFFSET, MAX_TRACKED_OFFSET);
    ctx->offset_y = clamp_i(ctx->offset_y + dy, -MAX_TRACKED_OFFSET, MAX_TRACKED_OFFSET);

    int dz = ctx->cfg->dead_zone;
    if (abs(ctx->offset_x) > dz || abs(ctx->offset_y) > dz) {
        ctx->state = SCROLL_SCROLLING;

        /* determine locked axis if direction_lock enabled */
        if (ctx->cfg->direction_lock) {
            if (abs(ctx->offset_y) >= abs(ctx->offset_x))
                ctx->locked_axis = 1; /* vertical */
            else
                ctx->locked_axis = 2; /* horizontal */
        }

        LOG_INFO("state_from=ARMED state_to=SCROLLING reason=dead_zone_exceeded");
        return true;
    }
    return false;
}

static double compute_speed(double offset, double k, double alpha, int dead_zone)
{
    if (offset == 0.0)
        return 0.0;
    double sign = (offset > 0) ? 1.0 : -1.0;
    double effective = fabs(offset) - (double)dead_zone;
    if (effective <= 0.0)
        return 0.0;
    return sign * k * pow(effective, alpha) * SPEED_GAIN;
}

struct scroll_output scroll_tick(struct scroll_ctx *ctx)
{
    struct scroll_output out = {0};

    if (ctx->state != SCROLL_SCROLLING)
        return out;

    const struct config *cfg = ctx->cfg;
    double dt = 1.0 / cfg->tick_rate;

    double dy = (double)ctx->offset_y;
    double dx = (double)ctx->offset_x;

    /* Keep model input bounded even if raw relative motion keeps arriving at screen edges. */
    dy = clamp_d(dy, -MAX_EFFECTIVE_OFFSET, MAX_EFFECTIVE_OFFSET);
    dx = clamp_d(dx, -MAX_EFFECTIVE_OFFSET, MAX_EFFECTIVE_OFFSET);

    /* apply direction lock */
    if (cfg->direction_lock) {
        if (ctx->locked_axis == 1)
            dx = 0.0;
        else if (ctx->locked_axis == 2)
            dy = 0.0;
    }

    /* apply horizontal disable */
    if (!cfg->horizontal)
        dx = 0.0;

    /* compute hi-res scroll values */
    double vy = compute_speed(dy, cfg->sensitivity, cfg->exponent, cfg->dead_zone);
    double vx = compute_speed(dx, cfg->sensitivity, cfg->exponent, cfg->dead_zone);

    double hires_v_d = vy * dt * 120.0;
    double hires_h_d = vx * dt * 120.0;

    hires_v_d = clamp_d(hires_v_d, -(double)MAX_HIRES_PER_TICK, (double)MAX_HIRES_PER_TICK);
    hires_h_d = clamp_d(hires_h_d, -(double)MAX_HIRES_PER_TICK, (double)MAX_HIRES_PER_TICK);

    ctx->hires_frac_v += hires_v_d;
    ctx->hires_frac_h += hires_h_d;

    int hires_v = (int)ctx->hires_frac_v;
    int hires_h = (int)ctx->hires_frac_h;

    ctx->hires_frac_v -= (double)hires_v;
    ctx->hires_frac_h -= (double)hires_h;

    hires_v = clamp_i(hires_v, -MAX_HIRES_PER_TICK, MAX_HIRES_PER_TICK);
    hires_h = clamp_i(hires_h, -MAX_HIRES_PER_TICK, MAX_HIRES_PER_TICK);

    /* apply natural scroll (invert direction) */
    if (cfg->natural_scroll) {
        hires_v = -hires_v;
        hires_h = -hires_h;
    }

    out.wheel_hires = hires_v;
    out.hwheel_hires = hires_h;

    /* legacy accumulator: emit REL_WHEEL every 120 hi-res units */
    ctx->accum_v += hires_v;
    ctx->accum_h += hires_h;

    if (abs(ctx->accum_v) >= 120) {
        out.wheel_legacy = ctx->accum_v / 120;
        ctx->accum_v -= out.wheel_legacy * 120;
    }
    if (abs(ctx->accum_h) >= 120) {
        out.hwheel_legacy = ctx->accum_h / 120;
        ctx->accum_h -= out.hwheel_legacy * 120;
    }

    return out;
}

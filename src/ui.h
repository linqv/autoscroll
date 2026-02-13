#ifndef UI_H
#define UI_H

#include <linux/input.h>

#include "scroll.h"

int ui_init(void);
int ui_server_fd(void);
void ui_on_server_readable(void);
void ui_on_input_event(const struct input_event *ev);
void ui_notify_state(const struct scroll_ctx *ctx);
void ui_notify_transition(const struct scroll_ctx *ctx,
                          enum scroll_state from,
                          enum scroll_state to);
void ui_shutdown(void);

#endif

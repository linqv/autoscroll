#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>

struct config {
    /* [device] */
    char device_name[256];
    char device_path[256];

    /* [scroll] */
    double sensitivity;      /* k, [0.1, 5.0], default 1.0 */
    double exponent;         /* alpha, [1.0, 2.5], default 1.5 */
    int    dead_zone;        /* pixels, [0, 32], default 3 */
    int    tick_rate;        /* Hz, [30, 500], default 125 */
    bool   direction_lock;

    /* [behavior] */
    bool exit_on_click;
    bool natural_scroll;
    bool horizontal;
    bool suppress_middle_click;
};

void config_defaults(struct config *cfg);
int  config_load(struct config *cfg, const char *path);

#endif

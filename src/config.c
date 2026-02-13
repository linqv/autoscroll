#include "config.h"
#include "log.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_defaults(struct config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->sensitivity = 0.17;
    cfg->exponent = 1.25;
    cfg->dead_zone = 2;
    cfg->tick_rate = 125;
    cfg->direction_lock = false;
    cfg->exit_on_click = true;
    cfg->natural_scroll = false;
    cfg->horizontal = true;
    cfg->suppress_middle_click = true;
}

/* --- minimal TOML parser --- */

static char *strip(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

static void strip_inline_comment(char *s)
{
    bool in_quotes = false;
    for (char *p = s; *p; p++) {
        if (*p == '"' && (p == s || p[-1] != '\\'))
            in_quotes = !in_quotes;
        if (!in_quotes && *p == '#') {
            *p = '\0';
            break;
        }
    }

    char *trimmed = strip(s);
    if (trimmed != s)
        memmove(s, trimmed, strlen(trimmed) + 1);
}

static double clamp_d(double v, double lo, double hi, double def, const char *name, int line)
{
    if (v < lo || v > hi) {
        LOG_WARN("line %d: %s=%.2f out of range [%.1f, %.1f], using default %.1f",
                 line, name, v, lo, hi, def);
        return def;
    }
    return v;
}

static int clamp_i(int v, int lo, int hi, int def, const char *name, int line)
{
    if (v < lo || v > hi) {
        LOG_WARN("line %d: %s=%d out of range [%d, %d], using default %d",
                 line, name, v, lo, hi, def);
        return def;
    }
    return v;
}

static bool parse_bool(const char *val, bool *out)
{
    if (strcmp(val, "true") == 0)  { *out = true;  return true; }
    if (strcmp(val, "false") == 0) { *out = false; return true; }
    return false;
}

static void set_value(struct config *cfg, const char *section,
                      const char *key, const char *val, int line)
{
    if (strcmp(section, "device") == 0) {
        if (strcmp(key, "name") == 0) {
            /* strip quotes */
            const char *s = val;
            size_t len = strlen(s);
            if (len >= 2 && s[0] == '"' && s[len-1] == '"') {
                snprintf(cfg->device_name, sizeof(cfg->device_name),
                         "%.*s", (int)(len - 2), s + 1);
            }
        } else if (strcmp(key, "path") == 0) {
            const char *s = val;
            size_t len = strlen(s);
            if (len >= 2 && s[0] == '"' && s[len-1] == '"') {
                snprintf(cfg->device_path, sizeof(cfg->device_path),
                         "%.*s", (int)(len - 2), s + 1);
            }
        } else {
            LOG_WARN("line %d: unknown key [device].%s", line, key);
        }
/* PLACEHOLDER_SET_VALUE_2 */
    } else if (strcmp(section, "scroll") == 0) {
        if (strcmp(key, "sensitivity") == 0) {
            cfg->sensitivity = clamp_d(atof(val), 0.01, 2.0, 0.17, "sensitivity", line);
        } else if (strcmp(key, "exponent") == 0) {
            cfg->exponent = clamp_d(atof(val), 1.0, 2.5, 1.25, "exponent", line);
        } else if (strcmp(key, "dead_zone") == 0) {
            cfg->dead_zone = clamp_i(atoi(val), 0, 32, 2, "dead_zone", line);
        } else if (strcmp(key, "tick_rate") == 0) {
            cfg->tick_rate = clamp_i(atoi(val), 30, 500, 125, "tick_rate", line);
        } else if (strcmp(key, "direction_lock") == 0) {
            if (!parse_bool(val, &cfg->direction_lock))
                LOG_WARN("line %d: invalid bool for direction_lock", line);
        } else {
            LOG_WARN("line %d: unknown key [scroll].%s", line, key);
        }
    } else if (strcmp(section, "behavior") == 0) {
        if (strcmp(key, "exit_on_click") == 0) {
            if (!parse_bool(val, &cfg->exit_on_click))
                LOG_WARN("line %d: invalid bool for exit_on_click", line);
        } else if (strcmp(key, "natural_scroll") == 0) {
            if (!parse_bool(val, &cfg->natural_scroll))
                LOG_WARN("line %d: invalid bool for natural_scroll", line);
        } else if (strcmp(key, "horizontal") == 0) {
            if (!parse_bool(val, &cfg->horizontal))
                LOG_WARN("line %d: invalid bool for horizontal", line);
        } else if (strcmp(key, "suppress_middle_click") == 0) {
            if (!parse_bool(val, &cfg->suppress_middle_click))
                LOG_WARN("line %d: invalid bool for suppress_middle_click", line);
        } else {
            LOG_WARN("line %d: unknown key [behavior].%s", line, key);
        }
    } else {
        LOG_WARN("line %d: unknown section [%s]", line, section);
    }
}

int config_load(struct config *cfg, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        LOG_WARN("cannot open config %s, using defaults", path);
        return -1;
    }

    char line_buf[512];
    char section[64] = "";
    int lineno = 0;

    while (fgets(line_buf, sizeof(line_buf), f)) {
        lineno++;
        char *line = strip(line_buf);

        if (*line == '\0' || *line == '#')
            continue;

        if (*line == '[') {
            char *end = strchr(line, ']');
            if (!end) {
                LOG_ERR("line %d: malformed section header", lineno);
                fclose(f);
                return -1;
            }
            *end = '\0';
            snprintf(section, sizeof(section), "%s", line + 1);
            continue;
        }

        char *eq = strchr(line, '=');
        if (!eq) {
            LOG_ERR("line %d: syntax error (no '=')", lineno);
            fclose(f);
            return -1;
        }

        *eq = '\0';
        char *key = strip(line);
        char *val = strip(eq + 1);
        strip_inline_comment(val);

        if (*section == '\0') {
            LOG_ERR("line %d: key '%s' outside any section", lineno, key);
            fclose(f);
            return -1;
        }

        set_value(cfg, section, key, val, lineno);
    }

    fclose(f);
    LOG_INFO("config loaded from %s", path);
    return 0;
}

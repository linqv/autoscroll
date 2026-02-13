#ifndef LOG_H
#define LOG_H

#include <stdbool.h>

enum log_level {
    LOG_ERROR = 0,
    LOG_WARN  = 1,
    LOG_INFO  = 2,
    LOG_DEBUG = 3,
};

void log_init(bool use_syslog, int verbose_level);
void log_cleanup(void);

void log_msg(enum log_level level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define LOG_ERR(...)   log_msg(LOG_ERROR, __VA_ARGS__)
#define LOG_WARN(...)  log_msg(LOG_WARN,  __VA_ARGS__)
#define LOG_INFO(...)  log_msg(LOG_INFO,  __VA_ARGS__)
#define LOG_DBG(...)   log_msg(LOG_DEBUG, __VA_ARGS__)

#endif

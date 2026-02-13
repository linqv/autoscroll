#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <syslog.h>
#include <time.h>

static bool g_use_syslog;
static int  g_verbose;

static const char *level_str[] = { "ERR", "WARN", "INFO", "DBG" };
static const int syslog_prio[] = { LOG_ERR, LOG_WARNING, LOG_INFO, LOG_DEBUG };

void log_init(bool use_syslog, int verbose_level)
{
    g_use_syslog = use_syslog;
    g_verbose = verbose_level;
    if (use_syslog)
        openlog("autoscroll", LOG_PID | LOG_NDELAY, LOG_USER);
}

void log_cleanup(void)
{
    if (g_use_syslog)
        closelog();
}

void log_msg(enum log_level level, const char *fmt, ...)
{
    if ((int)level > g_verbose)
        return;

    va_list ap;
    va_start(ap, fmt);

    if (g_use_syslog) {
        vsyslog(syslog_prio[level], fmt, ap);
    } else {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        fprintf(stderr, "[%5ld.%03ld] %-4s ",
                ts.tv_sec % 100000, ts.tv_nsec / 1000000,
                level_str[level]);
        vfprintf(stderr, fmt, ap);
        fputc('\n', stderr);
    }

    va_end(ap);
}

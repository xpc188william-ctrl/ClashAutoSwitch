#ifndef CLASH_SPEEDTEST_H
#define CLASH_SPEEDTEST_H

#include "app.h"

typedef struct {
    long long bytes;
    double seconds;
    double mbps;
} SpeedTestResult;

int speedtest_download(const char *proxy_host, int proxy_port, const char *url_template,
                       int size_kb, int timeout_sec, SpeedTestResult *out,
                       char *err, size_t err_cap);

#endif

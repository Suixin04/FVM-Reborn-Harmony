#pragma once

#include <cstdio>

#if defined(FVM_PLATFORM_OHOS)
#include <cstdarg>
#include <hilog/log.h>
#define FVM_LOG_DOMAIN 0x4656
#define FVM_LOG_TAG "FVM_Native"

__attribute__((format(printf, 2, 3)))
inline void FvmOhosLogPrint(LogLevel level, const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OH_LOG_Print(LOG_APP, level, FVM_LOG_DOMAIN, FVM_LOG_TAG, "%{public}s", buf);
}

#define FVM_LOGI(fmt, ...) FvmOhosLogPrint(LOG_INFO, fmt, ##__VA_ARGS__)
#define FVM_LOGW(fmt, ...) FvmOhosLogPrint(LOG_WARN, fmt, ##__VA_ARGS__)
#define FVM_LOGE(fmt, ...) FvmOhosLogPrint(LOG_ERROR, fmt, ##__VA_ARGS__)
#else
#define FVM_LOGI(fmt, ...) std::fprintf(stdout, "[FVM][I] " fmt "\n", ##__VA_ARGS__)
#define FVM_LOGW(fmt, ...) std::fprintf(stderr, "[FVM][W] " fmt "\n", ##__VA_ARGS__)
#define FVM_LOGE(fmt, ...) std::fprintf(stderr, "[FVM][E] " fmt "\n", ##__VA_ARGS__)
#endif

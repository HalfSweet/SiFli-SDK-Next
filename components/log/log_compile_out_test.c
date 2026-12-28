#define SF_LOG_MAX_LEVEL SF_LOG_WARN
#include "components/log/log.h"

/* No definition. Even an unoptimized build must remove the calls. */
extern int expensive_debug_value(void);

void log_test_at_warning_level(void)
{
    SF_LOGI("build", "ignored %d", expensive_debug_value());
    SF_LOGD("build", "ignored %d", expensive_debug_value());
    SF_LOGV("build", "ignored %d", expensive_debug_value());
    SF_LOGW("build", "retained");
}

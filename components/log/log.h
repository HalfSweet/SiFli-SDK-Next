#ifndef SF_LOG_H
#define SF_LOG_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Optional BSP text sink. Consumes the NUL-terminated text before returning.
 * Application context only. Delivery is best effort. */
void sf_log_write(const char *line);

/* Numeric constants also work in preprocessor expressions at each call site. */
typedef unsigned sf_log_level_t;
#define SF_LOG_NONE    0
#define SF_LOG_ERROR   1
#define SF_LOG_WARN    2
#define SF_LOG_INFO    3
#define SF_LOG_DEBUG   4
#define SF_LOG_VERBOSE 5

/* Includes the trailing newline and NUL. Long records end in "...\n". */
#define SF_LOG_LINE_CAPACITY 192

/* The default threshold starts at INFO. Exact tag overrides take precedence. */
bool sf_log_set_level(sf_log_level_t level);
sf_log_level_t sf_log_get_level(void);

/* Only override names have a length limit, measured in bytes excluding NUL.
 * The logger copies the name. Clearing an override restores the default. */
#define SF_LOG_TAG_SLOTS   8
#define SF_LOG_TAG_MAX_LEN 15
bool sf_log_set_tag_level(const char *tag, sf_log_level_t level);
bool sf_log_clear_tag_level(const char *tag);
bool sf_log_enabled(sf_log_level_t level, const char *tag);

/* The sink borrows tag and line until it returns. It runs synchronously,
 * serialized with other records and sink changes. Do not re-enter logging.
 * NULL restores BSP output. A failed change leaves the current sink in place. */
typedef void (*sf_log_sink_t)(sf_log_level_t level, const char *tag, const char *line, void *user);
bool sf_log_set_sink(sf_log_sink_t sink, void *user);

/* For dynamic levels. Returns true when a sink was called. See docs/logging.md
 * for the supported printf subset. Call from tasks or bare metal, never an ISR. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
bool sf_log_printf(sf_log_level_t level, const char *tag, const char *format, ...);

#ifdef __cplusplus
}
#endif

#ifndef SF_LOG_MAX_LEVEL
#define SF_LOG_MAX_LEVEL SF_LOG_VERBOSE
#endif
#if SF_LOG_MAX_LEVEL < SF_LOG_NONE || SF_LOG_MAX_LEVEL > SF_LOG_VERBOSE
#error "SF_LOG_MAX_LEVEL must be between SF_LOG_NONE and SF_LOG_VERBOSE"
#endif

/* Match the tag once before evaluating the format and its arguments. */
#define SF_LOG_RECORD(level, tag, ...)                                                             \
    do {                                                                                           \
        const char *const sf_log_record_tag_ = (tag);                                              \
        if (sf_log_enabled((level), sf_log_record_tag_)) {                                         \
            (void)sf_log_printf((level), sf_log_record_tag_, __VA_ARGS__);                         \
        }                                                                                          \
    } while (0)

#if SF_LOG_MAX_LEVEL >= SF_LOG_ERROR
#define SF_LOGE(...) SF_LOG_RECORD(SF_LOG_ERROR, __VA_ARGS__)
#else
#define SF_LOGE(...) ((void)0)
#endif
#if SF_LOG_MAX_LEVEL >= SF_LOG_WARN
#define SF_LOGW(...) SF_LOG_RECORD(SF_LOG_WARN, __VA_ARGS__)
#else
#define SF_LOGW(...) ((void)0)
#endif
#if SF_LOG_MAX_LEVEL >= SF_LOG_INFO
#define SF_LOGI(...) SF_LOG_RECORD(SF_LOG_INFO, __VA_ARGS__)
#else
#define SF_LOGI(...) ((void)0)
#endif
#if SF_LOG_MAX_LEVEL >= SF_LOG_DEBUG
#define SF_LOGD(...) SF_LOG_RECORD(SF_LOG_DEBUG, __VA_ARGS__)
#else
#define SF_LOGD(...) ((void)0)
#endif
#if SF_LOG_MAX_LEVEL >= SF_LOG_VERBOSE
#define SF_LOGV(...) SF_LOG_RECORD(SF_LOG_VERBOSE, __VA_ARGS__)
#else
#define SF_LOGV(...) ((void)0)
#endif

#endif

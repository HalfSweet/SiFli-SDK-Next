#include "components/log/log.h"
#include "components/runtime/mutex.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* A board without a console can still install an application sink. The BSP
 * overrides this fallback when it provides a raw text channel. */
__attribute__((weak)) void sf_log_write(const char *line)
{
    (void)line;
}

static atomic_uint threshold = SF_LOG_INFO;
static sf_mutex_t lock;
static sf_log_sink_t output;
static void *context;

/* No tag table reads outside the lock. An atomic count lets the common case
 * without any overrides check its threshold before taking the mutex. */
static atomic_uint tag_count;
static struct {
    char name[SF_LOG_TAG_MAX_LEN + 1];
    sf_log_level_t level;
} tags[SF_LOG_TAG_SLOTS];

/* Keep the record off task stacks. The lock protects both formatting and
 * delivery, so a successful sink change also drains the previous callback. */
static char line[SF_LOG_LINE_CAPACITY];
static const size_t limit = sizeof(line) - 2;

bool sf_log_set_level(sf_log_level_t level)
{
    if (level > SF_LOG_VERBOSE) {
        return false;
    }
    atomic_store_explicit(&threshold, level, memory_order_relaxed);
    return true;
}

sf_log_level_t sf_log_get_level(void)
{
    return atomic_load_explicit(&threshold, memory_order_relaxed);
}

static bool take_lock(void)
{
    /* No required init call, even during board startup. Never spin waiting for
     * a preempted task to publish the mutex on the first call. */
    enum { UNUSED, STARTING, READY };
    static atomic_uint state;
    unsigned expected = UNUSED;
    if (atomic_load(&state) != READY) {
        if (atomic_compare_exchange_strong(&state, &expected, STARTING)) {
            bool ok = sf_mutex_init(&lock);
            atomic_store(&state, ok ? READY : UNUSED);
            if (!ok) {
                return false;
            }
        } else if (expected != READY) {
            return false;
        }
    }
    return sf_mutex_take(&lock, 50);
}

static unsigned find_tag(const char *tag, unsigned count)
{
    for (unsigned i = 0; tag && i < count; ++i) {
        if (!strcmp(tags[i].name, tag)) {
            return i;
        }
    }
    return count;
}

static bool update_tag(const char *tag, sf_log_level_t level, bool clear)
{
    if (!tag || !*tag || level > SF_LOG_VERBOSE) {
        return false;
    }
    size_t length = 0;
    while (tag[length]) {
        if (++length > SF_LOG_TAG_MAX_LEN) {
            return false;
        }
    }
    if (!take_lock()) {
        return false;
    }
    unsigned count = atomic_load(&tag_count);
    unsigned i = find_tag(tag, count);
    bool ok = true;
    if (clear) {
        if (i < count) {
            tags[i] = tags[count - 1];
            atomic_store(&tag_count, count - 1);
        }
    } else if (i == SF_LOG_TAG_SLOTS) {
        ok = false;
    } else {
        memcpy(tags[i].name, tag, length + 1);
        tags[i].level = level;
        if (i == count) {
            atomic_store(&tag_count, count + 1);
        }
    }
    sf_mutex_give(&lock);
    return ok;
}

bool sf_log_set_tag_level(const char *tag, sf_log_level_t level)
{
    return update_tag(tag, level, false);
}

bool sf_log_clear_tag_level(const char *tag)
{
    return update_tag(tag, SF_LOG_NONE, true);
}

static sf_log_level_t effective_level(const char *tag)
{
    unsigned count = atomic_load(&tag_count);
    unsigned i = find_tag(tag, count);
    return i < count ? tags[i].level : sf_log_get_level();
}

bool sf_log_enabled(sf_log_level_t level, const char *tag)
{
    if (!level || level > SF_LOG_VERBOSE) {
        return false;
    }
    if (!atomic_load(&tag_count)) {
        return level <= sf_log_get_level();
    }
    if (!take_lock()) {
        return false;
    }
    bool enabled = level <= effective_level(tag);
    sf_mutex_give(&lock);
    return enabled;
}

bool sf_log_set_sink(sf_log_sink_t sink, void *user)
{
    if (!take_lock()) {
        return false;
    }
    output = sink;
    context = sink ? user : NULL;
    sf_mutex_give(&lock);
    return true;
}

typedef struct {
    size_t used;
    bool truncated;
} record_t;

static void put(record_t *r, char c)
{
    if (r->used == limit) {
        r->truncated = true;
    } else {
        line[r->used++] = c ? c : '?';
    }
}

static void text(record_t *r, const char *s)
{
    if (!s) {
        s = "(null)";
    }
    while (!r->truncated && *s) {
        put(r, *s++);
    }
}

static void number(record_t *r, uintptr_t value, bool negative, char spec, unsigned width,
                   bool zero)
{
    const char *digits = spec == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    unsigned base = spec == 'u' || spec == 'd' || spec == 'i' ? 10 : 16;
    char reversed[3 * sizeof(value)];
    unsigned n = 0;
    do {
        reversed[n++] = digits[value % base];
        value /= base;
    } while (value);

    unsigned count = n + (negative ? 1u : 0u);
    if (negative && zero) {
        put(r, '-');
    }
    for (; count < width; ++count) {
        put(r, zero ? '0' : ' ');
    }
    if (negative && !zero) {
        put(r, '-');
    }
    while (n) {
        put(r, reversed[--n]);
    }
}

static void format_message(record_t *r, const char *fmt, va_list args)
{
    while (!r->truncated && *fmt) {
        if (*fmt != '%') {
            put(r, *fmt++);
            continue;
        }
        ++fmt;
        switch (*fmt) {
        case '%':
            put(r, '%');
            ++fmt;
            continue;
        case 's':
            text(r, va_arg(args, const char *));
            ++fmt;
            continue;
        case 'c':
            put(r, (char)va_arg(args, int));
            ++fmt;
            continue;
        case 'p':
            text(r, "0x");
            number(r, (uintptr_t)va_arg(args, void *), false, 'x', 0, false);
            ++fmt;
            continue;
        }

        bool zero = *fmt == '0';
        if (zero) {
            ++fmt;
        }
        unsigned width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (unsigned)(*fmt++ - '0');
            if (width > limit || !width) {
                goto unsupported;
            }
        }
        char length = (*fmt == 'l' || *fmt == 'z') ? *fmt++ : 0;
        char spec = *fmt++;
        uintptr_t value;
        bool negative = false;
        if ((spec == 'd' || spec == 'i') && length != 'z') {
            long v = length ? va_arg(args, long) : va_arg(args, int);
            negative = v < 0;
            /* Unsigned subtraction also handles LONG_MIN. */
            value = negative ? 0 - (uintptr_t)v : (uintptr_t)v;
        } else if (spec == 'u' || spec == 'x' || spec == 'X') {
            value = length == 'l'   ? va_arg(args, unsigned long)
                    : length == 'z' ? va_arg(args, size_t)
                                    : va_arg(args, unsigned);
        } else {
            goto unsupported;
        }
        number(r, value, negative, spec, width, zero);
    }
    return;

unsupported:
    /* Stop here. The type and number of remaining arguments are unknown. */
    text(r, "<format?>");
}

bool sf_log_printf(sf_log_level_t level, const char *tag, const char *format, ...)
{
    if (!level || level > SF_LOG_VERBOSE || !format || !take_lock()) {
        return false;
    }
    if (level > effective_level(tag)) {
        sf_mutex_give(&lock);
        return false;
    }

    record_t r = {0};
    tag = tag ? tag : "-";
    put(&r, " EWIDV"[level]);
    text(&r, " (");
    text(&r, tag);
    text(&r, ") ");
    va_list args;
    va_start(args, format);
    format_message(&r, format, args);
    va_end(args);

    if (r.truncated) {
        r.used = limit - 3;
        r.truncated = false;
        text(&r, "...");
    }
    while (r.used && (line[r.used - 1] == '\n' || line[r.used - 1] == '\r')) {
        --r.used;
    }
    line[r.used++] = '\n';
    line[r.used] = '\0';

    if (output) {
        output(level, tag, line, context);
    } else {
        sf_log_write(line);
    }
    sf_mutex_give(&lock);
    return true;
}

#include "components/log/log.h"
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

extern void log_test_at_warning_level(void);

static size_t calls;
static char last[SF_LOG_LINE_CAPACITY];

void sf_log_write(const char *line)
{
    ++calls;
    snprintf(last, sizeof(last), "%s", line);
}

static void recursive_sink(sf_log_level_t level, const char *tag, const char *line, void *user)
{
    bool *verified = user;
    *verified = level == SF_LOG_DEBUG && !strcmp(tag, "outer") &&
                !sf_log_printf(SF_LOG_ERROR, "inner", "discarded") &&
                !strcmp(line, "D (outer) original\n");
}

enum { PER_THREAD = 100 };
static atomic_uint in_progress, completed, errors;

static void check_record(sf_log_level_t level, const char *tag, const char *line, void *user)
{
    if (atomic_fetch_add(&in_progress, 1)) {
        ++errors;
    }
    sched_yield();
    if (level != SF_LOG_INFO || user != &completed || (strcmp(tag, "one") && strcmp(tag, "two")) ||
        strcmp(line, !strcmp(tag, "one") ? "I (one) one\n" : "I (two) two\n")) {
        ++errors;
    }
    ++completed;
    --in_progress;
}

static void *writer(void *arg)
{
    for (int i = 0; i < PER_THREAD; ++i) {
        SF_LOGI((char *)arg, "%s", (char *)arg);
    }
    return NULL;
}

static int tag_filter_test(void)
{
    CHECK(sf_log_set_level(SF_LOG_WARN));
    char name[] = "spi";
    CHECK(sf_log_set_tag_level(name, SF_LOG_DEBUG));
    name[0] = 'x';
    CHECK(sf_log_enabled(SF_LOG_DEBUG, "spi"));
    CHECK(!sf_log_enabled(SF_LOG_DEBUG, "SPI"));
    CHECK(!sf_log_enabled(SF_LOG_DEBUG, name));
    int tags = 0, values = 0;
    SF_LOGD((++tags, "spi"), "selected %d", ++values);
    SF_LOGD((++tags, "spi1"), "dropped %d", ++values);
    CHECK(tags == 2 && values == 1 && !strcmp(last, "D (spi) selected 1\n"));
    CHECK(sf_log_set_tag_level("spi", SF_LOG_NONE));
    CHECK(!sf_log_printf(SF_LOG_ERROR, "spi", "suppressed"));
    CHECK(sf_log_clear_tag_level("spi") && sf_log_enabled(SF_LOG_WARN, "spi"));
    CHECK(!sf_log_enabled(SF_LOG_INFO, "spi"));

    CHECK(!sf_log_set_tag_level(NULL, SF_LOG_INFO));
    CHECK(!sf_log_set_tag_level("", SF_LOG_INFO));
    CHECK(!sf_log_set_tag_level("bad", SF_LOG_VERBOSE + 1));
    CHECK(!sf_log_set_tag_level("1234567890123456", SF_LOG_INFO));
    CHECK(sf_log_set_tag_level("123456789012345", SF_LOG_INFO));
    CHECK(!sf_log_enabled(SF_LOG_INFO, "1234567890123456"));
    CHECK(sf_log_clear_tag_level("123456789012345"));
    for (int i = 0; i < SF_LOG_TAG_SLOTS; ++i) {
        name[0] = (char)('a' + i);
        CHECK(sf_log_set_tag_level(name, SF_LOG_DEBUG));
    }
    CHECK(!sf_log_set_tag_level("extra", SF_LOG_INFO));
    CHECK(sf_log_set_tag_level("api", SF_LOG_ERROR));
    CHECK(!sf_log_enabled(SF_LOG_WARN, "api"));
    CHECK(sf_log_clear_tag_level("api"));
    CHECK(sf_log_enabled(SF_LOG_DEBUG, name));
    CHECK(sf_log_set_tag_level("extra", SF_LOG_INFO));
    for (int i = 1; i < SF_LOG_TAG_SLOTS; ++i) {
        name[0] = (char)('a' + i);
        CHECK(sf_log_clear_tag_level(name));
    }
    CHECK(sf_log_clear_tag_level("extra"));
    return 0;
}

int main(void)
{
    CHECK(sf_log_get_level() == SF_LOG_INFO);
    int effects = 0;
    SF_LOGD("debug", "%d", ++effects);
    CHECK(!calls && !effects);
    SF_LOGI("spi", "frame %08x %s %c %%", 0xabcdU, "ok", '!');
    CHECK(calls == 1 && !strcmp(last, "I (spi) frame 0000abcd ok ! %\n"));

    CHECK(!sf_log_set_level(SF_LOG_VERBOSE + 1) && sf_log_get_level() == SF_LOG_INFO);
    CHECK(sf_log_set_level(SF_LOG_NONE));
    SF_LOGE("quiet", "%d", ++effects);
    CHECK(calls == 1 && !effects);
    sf_log_write("raw");
    CHECK(calls == 2 && !strcmp(last, "raw"));

    CHECK(sf_log_set_level(SF_LOG_VERBOSE));
    log_test_at_warning_level();
    CHECK(calls == 3 && !strcmp(last, "W (build) retained\n"));
    CHECK(!sf_log_printf(SF_LOG_NONE, "bad", "invalid"));
    CHECK(!sf_log_printf(255, "bad", "invalid"));
    CHECK(!sf_log_printf(SF_LOG_ERROR, "bad", NULL));
    CHECK(calls == 3);

    char expected[SF_LOG_LINE_CAPACITY];
    SF_LOGV("n", "%d %ld %lu %zu %lX %05i %5d", INT_MIN, LONG_MIN, ULONG_MAX, SIZE_MAX, 0x1aUL, -17,
            -9);
    snprintf(expected, sizeof(expected), "V (n) %d %ld %lu %zu 1A -0017    -9\n", INT_MIN, LONG_MIN,
             ULONG_MAX, SIZE_MAX);
    CHECK(!strcmp(last, expected));
    SF_LOGE(NULL, "ptr=%p c=%c\r\n", (void *)(uintptr_t)0x12, 0);
    CHECK(!strcmp(last, "E (-) ptr=0x12 c=?\n"));

    /* Unsupported conversions fail closed before consuming more arguments. */
    SF_LOGW("fmt", "x=%f %u", 1.0, 7u);
    CHECK(!strcmp(last, "W (fmt) x=<format?>\n"));
    SF_LOGW("fmt", "%10000u", 1u);
    CHECK(!strcmp(last, "W (fmt) <format?>\n"));

    char message[SF_LOG_LINE_CAPACITY * 2];
    memset(message, 'x', sizeof(message) - 1);
    message[sizeof(message) - 1] = 0;
    SF_LOGI("long", "%s", message);
    CHECK(strlen(last) == sizeof(last) - 1);
    CHECK(!strcmp(last + sizeof(last) - 5, "...\n"));
    SF_LOGI(message, "unused");
    CHECK(!strcmp(last + sizeof(last) - 5, "...\n"));

    size_t before = calls;
    bool verified = false;
    CHECK(sf_log_set_sink(recursive_sink, &verified));
    SF_LOGD("outer", "original");
    CHECK(verified && calls == before);
    CHECK(sf_log_set_sink(check_record, &completed));
    pthread_t a, b;
    CHECK(!pthread_create(&a, NULL, writer, "one"));
    CHECK(!pthread_create(&b, NULL, writer, "two"));
    CHECK(!pthread_join(a, NULL) && !pthread_join(b, NULL));
    CHECK(!errors && completed == 2 * PER_THREAD && calls == before);
    CHECK(sf_log_set_sink(NULL, NULL));
    SF_LOGI("test", "restored");
    CHECK(calls == before + 1 && !strcmp(last, "I (test) restored\n"));
    return tag_filter_test();
}

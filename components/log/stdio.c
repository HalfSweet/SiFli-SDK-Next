#include "components/log/log.h"
#include <stdio.h>

/* Unbuffered, so that text without a newline and the last words before a fault
 * still appear. Every character takes the sink's lock on its own. */
static int put(char c, FILE *stream)
{
    (void)stream;
    const char text[] = {c, '\0'};
    sf_log_write(text);
    return (unsigned char)c;
}

static FILE output = FDEV_SETUP_STREAM(put, NULL, NULL, _FDEV_SETUP_WRITE);
FILE *const stdout = &output;
FILE *const stderr = &output;

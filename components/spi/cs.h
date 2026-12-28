#ifndef SF_SPI_CS_H
#define SF_SPI_CS_H

#include <stdbool.h>

/* The caller sets up an inactive line before transfer and retains context
 * through completion or stop. set must be infallible, bounded
 * and IRQ-safe, including with interrupts masked. Never call SPI from set.
 * selected=true asserts the line. The caller determines electrical polarity. */
typedef struct {
    void (*set)(void *context, bool selected);
    void *context;
} sf_spi_cs_t;

#endif

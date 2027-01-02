#ifndef SF_CLOCK_H
#define SF_CLOCK_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The clocks that software derives its timing from. */
typedef enum {
    SF_CLOCK_SYS,   /* Ahead of the HCLK divider: LCDC. */
    SF_CLOCK_HCLK,  /* CPU, SysTick, DMA, SDMMC. */
    SF_CLOCK_PCLK1, /* GPTIM1, BTIM1, ATIM, GPADC, TSEN. */
    SF_CLOCK_PCLK2, /* LPTIM on SF_LPTIM_PCLK2. */
    SF_CLOCK_PERI,  /* 48 MHz crystal at any HCLK: UART, SPI, I2C. */
    SF_CLOCK_DLL2,  /* Shared by the boot NOR and PSRAM. 0 while it is off. */
    SF_CLOCK_DLL3,  /* SF32LB58x auxiliary DLL for MPI3/MPI4/LCDC. 0 while off. */
} sf_clock_id_t;

/* The highest HCLK of any supported chip. A polling loop that counts for this rate
 * waits at least as long as intended when HCLK changes under it. */
#define SF_CLOCK_HCLK_MAX_HZ 240000000u

/* The present rate, read from the hardware. Any context. */
uint32_t sf_clock_get_hz(sf_clock_id_t id);

/* Change HCLK. The supply voltage, the DLL, the bus dividers and the RTOS tick
 * follow. Task context. SF_ERR_NOT_SUPPORTED for a rate that the chip does not
 * list. The error of a client that refuses, such as SF_ERR_BUSY, leaves all clocks
 * as they were. After SF_ERR_TIMEOUT the CPU runs from the crystal. */
sf_err_t sf_clock_set_hclk(uint32_t hz);

typedef struct {
    uint32_t sys_hz;
    uint32_t hclk_hz;
    uint32_t pclk1_hz;
    uint32_t pclk2_hz;
} sf_clock_rates_t;

/* A driver whose timing follows HCLK or a PCLK attaches one of these while it is
 * open. Drivers on SF_CLOCK_PERI need none. Every callback is optional and must
 * not call back into this API, except for sf_clock_get_hz. */
typedef struct sf_clock_client {
    /* Task context, before the change. Hold off new transfers, or refuse. */
    sf_err_t (*prepare)(void *user, const sf_clock_rates_t *next);
    /* Interrupts masked, right after a switch. Write dividers, never wait. A change
     * of the DLL first runs from the crystal for about 0.2 ms, so this is called for
     * 48 MHz and then for the rate that prepare agreed to. */
    void (*apply)(void *user, const sf_clock_rates_t *now);
    /* Task context. Pairs with every prepare that returned SF_OK, also when
     * another client refused. */
    void (*finish)(void *user);
    void *user;
    struct sf_clock_client *next; /* Owned by the clock driver while attached. */
} sf_clock_client_t;

/* Task context, otherwise SF_ERR_INVALID_STATE. A change in progress completes
 * first. The storage stays in place until detach. */
sf_err_t sf_clock_attach(sf_clock_client_t *client);
void sf_clock_detach(sf_clock_client_t *client);

/* A prepare callback for hardware that cannot follow a change while attached. */
sf_err_t sf_clock_refuse(void *user, const sf_clock_rates_t *next);

/* Share a clock that several devices run from, at present SF_CLOCK_DLL2. The first
 * user starts it, and the last one stops it unless the boot NOR runs from it.
 * SF_ERR_BUSY when it already runs at another rate. Task context. */
sf_err_t sf_clock_acquire(sf_clock_id_t id, uint32_t hz);
void sf_clock_release(sf_clock_id_t id);

#ifdef __cplusplus
}
#endif

#endif

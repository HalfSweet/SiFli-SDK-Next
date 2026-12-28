#ifndef SF_PTC_H
#define SF_PTC_H

#include "components/driver/error.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_ptc_controller sf_ptc_controller_t;
extern const sf_ptc_controller_t sf_ptc1;
typedef struct sf_ptc_counter *sf_ptc_handle_t;

/* Named positive-edge sources. The driver leaves the source timer untouched. */
typedef enum {
    SF_PTC_GPTIM1_UPDATE = 1,
    SF_PTC_GPTIM1_CH1,
    SF_PTC_GPTIM1_CH2,
    SF_PTC_GPTIM1_CH3,
    SF_PTC_GPTIM1_CH4,
    SF_PTC_GPTIM2_UPDATE,
    SF_PTC_GPTIM2_CH1,
    SF_PTC_BTIM1_UPDATE,
    SF_PTC_BTIM2_UPDATE,
    SF_PTC_ATIM1_UPDATE,
    SF_PTC_ATIM1_CH1,
    SF_PTC_ATIM1_CH2,
    SF_PTC_ATIM1_CH3,
    SF_PTC_ATIM1_CH4,
} sf_ptc_event_t;

typedef struct {
    unsigned channel; /* 1..4. Task n counts in the internal MEMn word. */
    sf_ptc_event_t event;
} sf_ptc_config_t;

/* Task context. One owner serializes all opens and closes on PTC1. Open
 * arms the counter from zero. Start the event source after opening. HCLK cannot
 * change while a counter of GPTIM1, BTIM1 or ATIM1 events is open. */
sf_err_t sf_ptc_open(const sf_ptc_controller_t *controller, const sf_ptc_config_t *config,
                     sf_ptc_handle_t *out);
/* A non-destructive snapshot modulo 2^32. Only success updates *count. */
sf_err_t sf_ptc_count(sf_ptc_handle_t counter, uint32_t *count);
/* Quiesce the source and let its last transfer complete before closing.
 * Restore the saved scratch word and release this channel. */
sf_err_t sf_ptc_close(sf_ptc_handle_t counter);

#ifdef __cplusplus
}
#endif
#endif

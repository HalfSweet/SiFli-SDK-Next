#ifndef SF_GPADC_H
#define SF_GPADC_H

#include "components/driver/error.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_gpadc_controller sf_gpadc_controller_t;
extern const sf_gpadc_controller_t sf_gpadc1;
typedef struct sf_gpadc *sf_gpadc_handle_t;

/* External inputs 0..6 on SF32LB52, 0..10 on SF32LB57. The application
 * owns analog pad routing. VBAT is internal on both families. */
typedef enum {
    SF_GPADC_IN0,
    SF_GPADC_IN1,
    SF_GPADC_IN2,
    SF_GPADC_IN3,
    SF_GPADC_IN4,
    SF_GPADC_IN5,
    SF_GPADC_IN6,
    SF_GPADC_IN7,
    SF_GPADC_IN8,
    SF_GPADC_IN9,
    SF_GPADC_IN10,
    SF_GPADC_VBAT,
} sf_gpadc_channel_t;

typedef enum {
    SF_GPADC_AVDD_DEFAULT,
    SF_GPADC_AVDD_1V8,
} sf_gpadc_supply_t;

typedef struct {
    sf_gpadc_supply_t supply; /* Select the analog supply wired on the board. */
} sf_gpadc_config_t;

/* Task context only. HCLK can change between conversions and not during one. */
sf_err_t sf_gpadc_open(const sf_gpadc_controller_t *controller, const sf_gpadc_config_t *config,
                       sf_gpadc_handle_t *out);
/* Synchronous single-ended conversions. Outputs are unsigned slot codes,
 * updated only on success. A scan uses one software trigger and writes
 * count results in channel-list order. Repeated inputs are allowed.
 * Each scan accepts 1..8 slots on SF32LB52 or 1..12 slots on SF32LB57. */
sf_err_t sf_gpadc_read(sf_gpadc_handle_t adc, sf_gpadc_channel_t channel, uint16_t *out);
sf_err_t sf_gpadc_scan(sf_gpadc_handle_t adc, const sf_gpadc_channel_t *channels, size_t count,
                       uint16_t *out);
/* Stop all users before closing. */
sf_err_t sf_gpadc_close(sf_gpadc_handle_t adc);

#ifdef __cplusplus
}
#endif
#endif

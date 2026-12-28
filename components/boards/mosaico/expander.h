#ifndef SF_MOSAICO_EXPANDER_H
#define SF_MOSAICO_EXPANDER_H

#include "components/i2c_master/i2c_master.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Outputs of the TCA9555 at 0x20. The names state the function of a high level.
 * The sensor supply is on P07. It feeds the pull-ups of this I2C bus, so it stays
 * high and has no name here. */
typedef enum {
    SF_MOSAICO_ANTENNA = 1u << 0, /* 2.4 GHz antenna switch. The polarity is not verified. */
    SF_MOSAICO_WIFI_KEY = 1u << 1,
    SF_MOSAICO_WIFI_WAKE = 1u << 3,
    SF_MOSAICO_SPEAKER_ON = 1u << 4,
    SF_MOSAICO_MICROPHONE_ON = 1u << 5,
    SF_MOSAICO_WIFI_ON = 1u << 6,
    SF_MOSAICO_5V_ON = 1u << 10, /* Pins 36-39 of the expansion connector. */
    SF_MOSAICO_PANEL_VCI = 1u << 11,
    SF_MOSAICO_TOUCH_RUN = 1u << 12, /* Low resets the touch controller. */
    SF_MOSAICO_MOTOR_ON = 1u << 13,
    SF_MOSAICO_PANEL_RUN = 1u << 14, /* Low resets the panel. */
    SF_MOSAICO_PANEL_ON = 1u << 15,  /* Panel and touch supply. */
} sf_mosaico_output_t;

/* Switch every output off except the sensor supply. The expander keeps its state
 * across a CPU reset, so this also ends what a previous image left on.
 * The owner of the bus calls it once before other tasks use the expander.
 * Further calls with the same bus change nothing. */
sf_err_t sf_mosaico_expander_open(sf_i2c_bus_handle_t bus);
/* Set one or more outputs. Task context only. */
sf_err_t sf_mosaico_expander_set(uint16_t outputs, bool high);

#ifdef __cplusplus
}
#endif
#endif

#ifndef SF_AW9523_H
#define SF_AW9523_H

#include <stdbool.h>
#include <stdint.h>
#include "components/i2c_master/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { SF_AW9523_PORT0, SF_AW9523_PORT1 } sf_aw9523_port_t;

/* Initialize device with an open bus and a 7-bit address. Keep the bus open through
 * restore. Use one client per port and serialize compound operations on it.
 * Only claimed bits may change. No expander-wide reset or power sequencing. */
typedef struct {
    sf_i2c_device_t device;
    sf_aw9523_port_t port;
    uint8_t saved_output, saved_mode, saved_config, claimed;
    bool ready;
} sf_aw9523_t;

bool sf_aw9523_probe(sf_aw9523_t *chip, sf_aw9523_port_t port);
bool sf_aw9523_open(sf_aw9523_t *chip, uint8_t mask, bool initial);
bool sf_aw9523_write(sf_aw9523_t *chip, uint8_t mask, bool high);
bool sf_aw9523_read(sf_aw9523_t *chip, uint8_t mask, bool *high);
bool sf_aw9523_restore(sf_aw9523_t *chip);

#ifdef __cplusplus
}
#endif

#endif

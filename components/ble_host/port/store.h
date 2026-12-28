#pragma once

#include "components/nvs/nvs.h"

/* Bond records in a caller-owned NVS handle. Open before bt_enable. Load on the
 * Host work queue once the controller answers. Both return a Zephyr errno. */
int sf_host_store_open(sf_nvs_handle_t nvs);
int sf_host_store_load(void);

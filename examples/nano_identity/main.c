#include "components/efuse/efuse.h"
#include "components/rng/rng.h"
#include "components/runtime/api.h"

/* Inspect these in a debugger. No pin routing, console or external hardware. */
static sf_chip_uid_t uid;
static uint8_t sample[24];

int sf_app_main(void)
{
    sf_err_t err = sf_efuse_read_uid(&uid);
    return err == SF_OK ? sf_rng_fill(sample, sizeof(sample)) : err;
}

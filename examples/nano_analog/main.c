#include "components/gpadc/gpadc.h"
#include "components/runtime/api.h"
#include "components/tsen/tsen.h"

/* Inspect these results in a debugger. Both measurements use internal inputs. */
volatile uint16_t vbat_raw;
volatile int32_t die_millicelsius;

int sf_app_main(void)
{
    const sf_gpadc_config_t config = {.supply = SF_GPADC_AVDD_DEFAULT};
    sf_gpadc_handle_t adc;
    sf_err_t err = sf_gpadc_open(&sf_gpadc1, &config, &adc);
    if (err != SF_OK) {
        return err;
    }
    uint16_t raw;
    err = sf_gpadc_read(adc, SF_GPADC_VBAT, &raw);
    if (err == SF_OK) {
        vbat_raw = raw;
        sf_tsen_sample_t sample;
        err = sf_tsen_read(&sample);
        if (err == SF_OK) {
            die_millicelsius = sample.millicelsius;
        }
    }
    sf_err_t closed = sf_gpadc_close(adc);
    return err == SF_OK ? closed : err;
}

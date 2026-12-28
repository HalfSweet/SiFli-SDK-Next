/* The application chooses PA41 directly on SF32LB52JUD6. */
#include "components/delay/delay.h"
#include "components/cmsis/cm33.h"
#include "components/gpio/gpio.h"
#include "components/pinmux/pinmux.h"

static const sf_gpio_line_t probe = {&sf_gpio1, SF_PA41 - SF_PA00};
volatile int probe_result;

_Noreturn void sf_entry(void)
{
    static const sf_pin_config_t output = {
        .signal = SF_GPIO, .pull = SF_PULL_NONE, .input = SF_INPUT_ENABLE};
    bool high, low;
    probe_result = -1;
    if (sf_gpio_configure(probe, SF_GPIO_OUTPUT_LOW) == SF_OK &&
        sf_pin_configure(SF_PA41, &output) == SF_OK && sf_gpio_write(probe, true) == SF_OK) {
        bool raised = sf_gpio_latch(probe, &high) == SF_OK && high;
        sf_poll_delay_ms(5);
        if (sf_gpio_write(probe, false) == SF_OK && sf_gpio_latch(probe, &low) == SF_OK && !low &&
            raised) {
            probe_result = 1;
        }
    }
    for (;;) {
        __WFI();
    }
}

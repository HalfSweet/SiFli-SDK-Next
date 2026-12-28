#include "components/output/output.h"
#include "components/gpio/gpio.h"
#include "components/pinmux/pinmux.h"

/* Logical outputs probe and aux on header positions 5 and 3. */
static const sf_pad_t pads[] = {SF_PA41, SF_PA42};
enum { PAD_COUNT = sizeof(pads) / sizeof(pads[0]) };

static sf_gpio_line_t gpio_line(uint32_t pin)
{
    return (sf_gpio_line_t){&sf_gpio1, pads[pin] - SF_PA00};
}

bool sf_output_open(uint32_t pin)
{
    static const sf_pin_config_t output = {
        .signal = SF_GPIO, .pull = SF_PULL_NONE, .input = SF_INPUT_ENABLE};
    return pin < PAD_COUNT && sf_gpio_configure(gpio_line(pin), SF_GPIO_OUTPUT_LOW) == SF_OK &&
           sf_pin_configure(pads[pin], &output) == SF_OK;
}

bool sf_output_write(uint32_t pin, bool high)
{
    return pin < PAD_COUNT && sf_gpio_write(gpio_line(pin), high) == SF_OK;
}

bool sf_output_latch(uint32_t pin, bool *high)
{
    return pin < PAD_COUNT && sf_gpio_latch(gpio_line(pin), high) == SF_OK;
}

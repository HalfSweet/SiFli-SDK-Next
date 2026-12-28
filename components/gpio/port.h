#ifndef SF_GPIO_PORT_H
#define SF_GPIO_PORT_H
#include "components/gpio/gpio.h"

struct sf_gpio_port {
    uint32_t count;
};

static inline bool sf_gpio_valid(sf_gpio_line_t line)
{
    return line.port == &sf_gpio1 && line.index < sf_gpio1.count;
}
#endif

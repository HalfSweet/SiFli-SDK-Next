#ifndef SF_GPIO_H
#define SF_GPIO_H

#include "components/driver/error.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sf_gpio_port sf_gpio_port_t;
extern const sf_gpio_port_t sf_gpio1;

/* GPIO line numbers are local to the controller. Route pads separately. */
typedef struct {
    const sf_gpio_port_t *port;
    uint32_t index;
} sf_gpio_line_t;

typedef enum {
    SF_GPIO_INPUT,
    SF_GPIO_OUTPUT_LOW,
    SF_GPIO_OUTPUT_HIGH,
} sf_gpio_mode_t;

/* Serialize changes to one line. Configure the initial latch before routing
 * an output. Set/clear writes to different lines are independent. */
sf_err_t sf_gpio_configure(sf_gpio_line_t line, sf_gpio_mode_t mode);
sf_err_t sf_gpio_write(sf_gpio_line_t line, bool high);
sf_err_t sf_gpio_read(sf_gpio_line_t line, bool *high);
sf_err_t sf_gpio_latch(sf_gpio_line_t line, bool *high);

typedef enum {
    SF_GPIO_RISING,
    SF_GPIO_FALLING,
    SF_GPIO_BOTH,
} sf_gpio_edge_t;
typedef void (*sf_gpio_callback_t)(sf_gpio_line_t line, void *user);

/* Watch configures the line as an input. Register and unregister in task
 * context. The callback runs in GPIO1_IRQHandler at priority 5 and must
 * not block. Keep user alive until unwatch returns. */
sf_err_t sf_gpio_watch(sf_gpio_line_t line, sf_gpio_edge_t edge, sf_gpio_callback_t callback,
                       void *user);
sf_err_t sf_gpio_unwatch(sf_gpio_line_t line);

#ifdef __cplusplus
}
#endif
#endif

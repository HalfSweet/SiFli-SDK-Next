#ifndef SF_PWM_H
#define SF_PWM_H
#include "components/timer/timer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Edge-aligned, active high PWM on a periodic timer. Configure channels 1..4
 * while stopped. A running channel latches duty changes on the next update.
 * Disable all input capture channels before configuring PWM. Route the
 * matching GPTIM signal separately in the application or BSP. */
sf_err_t sf_pwm_set(sf_timer_handle_t timer, unsigned channel, uint32_t high_ticks);
sf_err_t sf_pwm_disable(sf_timer_handle_t timer, unsigned channel);

#ifdef __cplusplus
}
#endif
#endif

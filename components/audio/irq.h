#ifndef SF_AUDIO_IRQ_H
#define SF_AUDIO_IRQ_H

#include <stdint.h>

/* Keep the period callback out of a short update of what it reads. The single
 * core runs the callback to its end, so nothing else needs a lock. Host tests
 * call the callback themselves. Never block while masked. */
#if defined(__ARM_ARCH_8M_MAIN__)
#include "components/cmsis/cm33.h"
static inline uint32_t sf_audio_irq_save(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    return mask;
}
static inline void sf_audio_irq_restore(uint32_t mask)
{
    __set_PRIMASK(mask);
}
#else
static inline uint32_t sf_audio_irq_save(void)
{
    return 0;
}
static inline void sf_audio_irq_restore(uint32_t mask)
{
    (void)mask;
}
#endif
#endif

#ifndef SF_DMA_IRQ_H
#define SF_DMA_IRQ_H

#include <stdint.h>

/* Called by the per-image vector entries for granted DMAC1 or GPDMA1 channels. */
void sf_dma_handle_irq(unsigned channel);

/* Synchronize a short publication or teardown with the single-core IRQ path.
 * Host models invoke the simulated IRQ explicitly. Never block while masked. */
#if defined(__ARM_ARCH_8M_MAIN__)
#include "components/cmsis/cm33.h"
static inline uint32_t sf_dma_irq_save(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    return mask;
}
static inline void sf_dma_irq_restore(uint32_t mask)
{
    __set_PRIMASK(mask);
}
#else
static inline uint32_t sf_dma_irq_save(void)
{
    return 0;
}
static inline void sf_dma_irq_restore(uint32_t mask)
{
    (void)mask;
}
#endif
#endif

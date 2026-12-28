"""Turn the product's exclusive DMA1 channel claims into an image-local pool."""

def dma_bindings(instances):
    """Emit the pool mask after validating the board's channel encodings."""
    mask = 0
    lines = ['#include "components/dma/irq.h"']
    for instance in instances.values():
        binding = instance["bindings"]["lease"]
        number = binding["value"]
        if number < 1 or number > 8 or binding["resource"] != "dma:dma1.ch%d" % number:
            fail("Expected a DMA1 channel 1..8, got %s" % binding)
        mask = mask | (1 << (number - 1))
        lines.append("void DMAC1_CH%d_IRQHandler(void) { sf_dma_handle_irq(%d); }" % (number, number))
    return lines + ["const uint32_t app_dma_channels = %dU;" % mask]

#include "components/dma/transfer.h"
#include "ll_dmac.h"

/* SF32LB52 DMAC1. Each channel ends with a burst-size register, and its
 * request selector occupies six bits in a shared CSELR byte. */
void sf_dma_port_enable(void)
{
    sf_clock_enable(SF_GATE_DMAC1);
}

bool sf_dma_port_available(unsigned channel)
{
    return !ll_dmac_is_enabled_channel(ll_dmac_get_channel(hwp_dmac1, channel));
}

unsigned sf_dma_port_width(sf_dma_request_t request)
{
    /* This chip has no PTM. The audio processor moves words. */
    return request >= SF_DMA_AUDPRC_TX0 ? 4 : request >= SF_DMA_PTM1_RX0 ? 0 : 1;
}

void sf_dma_port_select(unsigned channel, sf_dma_request_t request)
{
    if (request != SF_DMA_MEMORY) {
        /* The allocator holds the pool lock for this shared register update. */
        ll_dmac_set_channel_request(hwp_dmac1, channel, endpoints[request].source);
    }
}

sf_err_t sf_dma_port_start(unsigned channel, sf_dma_request_t request, void *dst, const void *src,
                           size_t size, sf_dma_mode_t mode)
{
    sf_err_t valid = check_transfer(channel, &dst, &src, size);
    if (valid != SF_OK) {
        return valid;
    }

    ll_dmac_channel_t *ch = ll_dmac_get_channel(hwp_dmac1, channel);
    uint32_t config = DMAC_CCR1_MINC;
    uintptr_t device = endpoints[request].data;
    if (request == SF_DMA_MEMORY) {
        config |= DMAC_CCR1_MEM2MEM | DMAC_CCR1_PINC;
        device = (uintptr_t)src;
    } else if (!dst) {
        config |= DMAC_CCR1_DIR;
    } else {
        config |= LL_DMAC_PRIORITY_HIGH;
    }

    const unsigned width = sf_dma_port_width(request);
    if (width == 4) {
        config |= DMAC_CCR1_PSIZE_1 | DMAC_CCR1_MSIZE_1;
    }

    ll_dmac_clear_flag_gi(hwp_dmac1, channel);
    prepare_irq(channel, mode);
    config |= DMAC_CCR1_TCIE | DMAC_CCR1_TEIE;
    if (mode == DMA_RING) {
        config |= DMAC_CCR1_CIRC | DMAC_CCR1_HTIE;
    }
    WRITE_REG(ch->CCR, config);
    /* One access per peripheral request. Clear any previous owner's burst. */
    ll_dmac_set_burst_size(ch, 0);
    ll_dmac_set_cpar(ch, device);
    ll_dmac_set_cm0ar(ch, (uintptr_t)(dst ? dst : src));
    ll_dmac_set_ndt(ch, size / width);
    __DMB();
    ll_dmac_enable_channel(ch);
    return SF_OK;
}

sf_err_t sf_dma_port_wait(unsigned channel)
{
    return wait_for_transfer(channel, &ll_dmac_get_channel(hwp_dmac1, channel)->CNDTR);
}

void sf_dma_port_listen(unsigned channel, bool on)
{
    listen(channel, on);
}

uint32_t sf_dma_port_remaining(unsigned channel)
{
    return READ_REG(ll_dmac_get_channel(hwp_dmac1, channel)->CNDTR);
}

uint32_t sf_dma_port_ack(unsigned channel)
{
    return ack_channel(channel, READ_REG(ll_dmac_get_channel(hwp_dmac1, channel)->CCR));
}

void sf_dma_port_stop(unsigned channel)
{
    NVIC_DisableIRQ(channel_irq(channel));
    ll_dmac_channel_t *ch = ll_dmac_get_channel(hwp_dmac1, channel);
    CLEAR_BIT(ch->CCR,
              DMAC_CCR1_EN | DMAC_CCR1_TCIE | DMAC_CCR1_HTIE | DMAC_CCR1_TEIE | DMAC_CCR1_CIRC);
    (void)READ_REG(ch->CCR);
    ll_dmac_clear_flag_gi(hwp_dmac1, channel);
    __DSB();
    NVIC_ClearPendingIRQ(channel_irq(channel));
}

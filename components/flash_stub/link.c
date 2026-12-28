/* USART1, time and reset. */
#include "components/clock/clock.h"
#include "components/cmsis/cm33.h"
#include "components/dma/dma.h"
#include "components/flash_stub/port.h"
#include "components/uart/dma.h"
#include "components/uart/uart.h"

#include "ll_hpsys_aon.h"
#include "ll_rcc.h"
#include "register.h"

extern const uint32_t app_dma_channels;

/* 27 ms at 6 Mbaud. The longest step of the stub, a check of 64 KiB, takes less. */
static uint8_t ring[16 * 1024];
static size_t taken;
static sf_dma_channel_t rx, tx;
static volatile bool sending;

void port_start(void)
{
    /* The boot ROM of SF32LB52 runs from the internal oscillator without calibration, at about
     * half of 48 MHz. HCLK cannot change from there, so take the crystal first. */
    ll_aon_hxt48_req_set(hwp_hpsys_aon, LL_AON_PM_ACTIVE);
    for (uint32_t n = 48000; n && !ll_aon_hxt48_is_ready(hwp_hpsys_aon); --n) {
    }
    if (ll_aon_hxt48_is_ready(hwp_hpsys_aon)) {
        ll_rcc_set_sys_clock_source(hwp_hpsys_rcc, LL_RCC_SYS_CLKSRC_HXT48);
        __DSB();
    }
    /* Every rate works. The crystal alone, as on the letter series of SF32LB52, only makes the
     * decoder slower. */
    (void)sf_clock_set_hclk(240000000);
}

uint32_t port_ms(void)
{
    static uint32_t last, rest, ms;
    if (!(DCB->DEMCR & DCB_DEMCR_TRCENA_Msk)) {
        DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    }
    /* The stub asks far more often than the counter wraps. */
    const uint32_t now = DWT->CYCCNT, per_ms = sf_clock_get_hz(SF_CLOCK_HCLK) / 1000;
    rest += now - last;
    last = now;
    ms += rest / per_ms;
    rest %= per_ms;
    return ms;
}

uint32_t port_chip(void)
{
    return hwp_hpsys_cfg->IDR;
}

void port_reset(void)
{
    while (port_sending()) {
    }
    (void)sf_uart_hw_drain(&sf_uart_hw1);
    NVIC_SystemReset();
}

static void received(sf_dma_event_t event, void *user)
{
    (void)user;
    (void)event;
}

static void sent(sf_dma_event_t event, void *user)
{
    (void)user;
    (void)event;
    sending = false;
}

static void must(sf_err_t err)
{
    if (err != SF_OK) {
        __builtin_trap();
    }
}

size_t port_receive(const uint8_t **data)
{
    if (sf_uart_hw_dma_rx_fault(&sf_uart_hw1)) {
        (void)sf_uart_hw_dma_rx_clear_error(&sf_uart_hw1);
    }
    const size_t head = sizeof(ring) - sf_dma_remaining(rx);
    *data = ring + taken;
    return (head < taken ? sizeof(ring) : head) - taken;
}

void port_consume(size_t size)
{
    taken = (taken + size) % sizeof(ring);
}

bool port_sending(void)
{
    return sending;
}

void port_send(const uint8_t *data, size_t size)
{
    sending = true;
    must(sf_dma_tx_async(tx, data, size, false, sent, NULL));
}

bool port_can_baud(uint32_t rate)
{
    return rate >= 9600 && rate <= 6000000;
}

void port_set_baud(uint32_t rate)
{
    static bool ready;
    static sf_uart_hw_state_t state;
    if (!ready) {
        ready = true;
        must(sf_dma_init(app_dma_channels));
        must(sf_dma_acquire(SF_DMA_UART1_RX, &rx));
        must(sf_dma_acquire(SF_DMA_UART1_TX, &tx));
        must(sf_dma_rx_async(rx, ring, sizeof(ring), true, received, NULL));
    }
    while (port_sending()) {
    }
    (void)sf_uart_hw_drain(&sf_uart_hw1);
    must(sf_uart_hw_open(&sf_uart_hw1, rate, false, &state));
    sf_uart_hw_dma_rx_begin(&sf_uart_hw1);
    sf_uart_hw_dma_tx_begin(&sf_uart_hw1);
}

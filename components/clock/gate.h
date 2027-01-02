#ifndef SF_CLOCK_GATE_H
#define SF_CLOCK_GATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The clock gates of the HCPU peripherals: 32 * (register - 1) + bit in ENRx, ESRx,
 * ECRx and RSTRx. gate.c checks them against the register definitions. */
typedef enum {
    SF_GATE_DMAC1 = 0,
    SF_GATE_MAILBOX1 = 1,
    SF_GATE_PINMUX1 = 2,
    SF_GATE_USART1 = 3,
    SF_GATE_USART2 = 4,
    SF_GATE_EZIP1 = 5,
    SF_GATE_EPIC = 6,
    SF_GATE_LCDC1 = 7,
    SF_GATE_I2S1 = 8,
    SF_GATE_SYSCFG1 = 10,
    SF_GATE_EFUSEC = 11,
    SF_GATE_AES = 12,
    SF_GATE_CRC1 = 13,
    SF_GATE_TRNG = 14,
    SF_GATE_GPTIM1 = 15,
    SF_GATE_GPTIM2 = 16,
    SF_GATE_BTIM1 = 17,
    SF_GATE_BTIM2 = 18,
    SF_GATE_SPI1 = 20,
    SF_GATE_SPI2 = 21,
    SF_GATE_SECU1 = 23,
    SF_GATE_PDM1 = 25,
    SF_GATE_I2C1 = 27,
    SF_GATE_I2C2 = 28,
    SF_GATE_GPIO1 = 32 + 0,
    SF_GATE_MPI1 = 32 + 1,
    SF_GATE_MPI2 = 32 + 2,
    SF_GATE_SDMMC1 = 32 + 4,
    SF_GATE_USBC = 32 + 6,
    SF_GATE_I2C3 = 32 + 8,
    SF_GATE_ATIM1 = 32 + 9,
    SF_GATE_USART3 = 32 + 12,
    SF_GATE_AUDCODEC = 32 + 19,
    SF_GATE_AUDPRC = 32 + 20,
    SF_GATE_GPADC = 32 + 22,
    SF_GATE_I2C4 = 32 + 25,
    /* SF32LB52 */
    SF_GATE_EXTDMA = 22,
    SF_GATE_PTC1 = 31,
    SF_GATE_TSEN = 32 + 23,
    /* SF32LB57 */
    SF_GATE_I2S2 = 9,
    SF_GATE_PWM1 = 19,
    SF_GATE_PDM2 = 26,
    SF_GATE_PTM1 = 31,
    SF_GATE_MPI3 = 32 + 3,
    SF_GATE_SDMMC2 = 32 + 5,
    SF_GATE_ATIM2 = 32 + 10,
    SF_GATE_DCMI = 32 + 13,
    SF_GATE_CAN1 = 32 + 17,
    SF_GATE_CAN2 = 32 + 18,
    SF_GATE_JPEGD = 32 + 24,
    /* SF32LB58 */
    SF_GATE_DMAC2 = 23,
    SF_GATE_NNACC1 = 24,
    SF_GATE_DSIHOST = 29,
    SF_GATE_DSIPHY = 30,
    SF_GATE_MPI4 = 32 + 11,
    SF_GATE_EZIP2 = 32 + 13,
    SF_GATE_GPU = 32 + 21,
    SF_GATE_JENC = 32 + 22,
    SF_GATE_JDEC = 32 + 23,
    SF_GATE_ACPU = 32 + 31,
} sf_gate_t;

/* On is on and off is off, whatever the state before. A driver enables its gate in
 * open and disables it in close. DMAC1, PINMUX1, EFUSEC and GPIO1 have several users
 * and stay on. USART1 has no gate, only a reset. Any context. */
void sf_clock_enable(sf_gate_t gate);
void sf_clock_disable(sf_gate_t gate);

/* Put all registers of an enabled peripheral back to their reset values. */
void sf_clock_reset(sf_gate_t gate);

#ifdef __cplusplus
}
#endif

#endif

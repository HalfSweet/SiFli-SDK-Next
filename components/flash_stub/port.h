#ifndef SF_FLASH_STUB_PORT_H
#define SF_FLASH_STUB_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "components/flash_stub/protocol.h"

/* What the stub needs from the chip. Nothing here waits for the NOR to finish. */

void port_start(void); /* Run the CPU at its highest rate. Call this first. */
uint32_t port_ms(void);
uint32_t port_chip(void);        /* The IDR register. */
_Noreturn void port_reset(void); /* Waits for the last byte of port_send(). */

/* USART1. Reception runs in the background into a ring. */
size_t port_receive(const uint8_t **data); /* The next contiguous unread bytes. */
void port_consume(size_t size);
bool port_sending(void);
/* data stays in place until port_sending() returns false. */
void port_send(const uint8_t *data, size_t size);
bool port_can_baud(uint32_t rate);
void port_set_baud(uint32_t rate); /* Waits for the last byte of port_send(). */

typedef struct {
    uint32_t base, size, jedec;
} nor_info_t;

/* Set up the NOR that owns this address. STUB_E_NO_NOR if none answers. STUB_E_BUSY while it
 * erases since before the chip restarted. The other functions work on the NOR of the last
 * call. They take absolute addresses. */
uint8_t nor_open(uint32_t address, const nor_info_t **info);
/* An erase or a program runs. Everything below has to wait until it ends. */
bool nor_busy(void);
void nor_erase(uint32_t address, uint32_t size); /* 4, 32 or 64 KiB, aligned. */
void nor_erase_chip(void);
void nor_program(uint32_t address, const uint32_t page[STUB_PAGE / 4]);
const uint32_t *nor_view(uint32_t address);
bool nor_digest(uint32_t sector, uint8_t out[STUB_DIGEST]);

#endif

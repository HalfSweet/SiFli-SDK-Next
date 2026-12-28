#ifndef SF_FLASH_PORT_H
#define SF_FLASH_PORT_H

#include <stdint.h>

/* One NOR transaction each. Addresses are offsets into the physical device,
 * independent of the address alias. Buffers are word aligned and in SRAM. */
enum { SF_FLASH_CHUNK = 64 };

/* size: 4..SF_FLASH_CHUNK, a multiple of four. */
void sf_flash_port_read(uint32_t address, uint32_t *words, uint32_t size);
/* The range must not cross a SF_FLASH_CHUNK boundary. */
void sf_flash_port_program(uint32_t address, const uint32_t *words, uint32_t size);
void sf_flash_port_erase(uint32_t address);
/* Drop the CPU's cache lines for a mapped range after its contents changed. */
void sf_flash_port_invalidate(uint32_t cpu_address, uint32_t size);

/* Distance between the linked and the physical address of the running
 * application. Zero selects slot A. */
uint32_t sf_flash_port_displacement(void);
/* Show size bytes at address + displacement when the CPU accesses address.
 * Only for code that executes outside the NOR. */
void sf_flash_port_map(uint32_t address, uint32_t size, uint32_t displacement);

#endif

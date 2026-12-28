#ifndef SF_FAKE_NOR_H
#define SF_FAKE_NOR_H

#include <stdint.h>

/* A NOR shared by child processes. Each child is one power cycle. The cut-th
 * program or erase changes a random part of its bits and ends the child. */
enum { FAKE_NOR_SIZE = 0x20000, FAKE_POWER_LOST = 77 };

extern uint8_t *fake_nor;
extern uint32_t fake_displacement;

void fake_nor_reset(void);
/* Run in a new process. Returns its exit status. cut < 0 keeps the power on. */
int fake_power_cycle(int (*run)(void *), void *context, int cut);

#endif

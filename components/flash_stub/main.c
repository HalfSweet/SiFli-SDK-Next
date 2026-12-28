#include "components/cmsis/cm33.h"
#include "components/flash_stub/port.h"
#include "components/flash_stub/stub.h"

_Noreturn void sf_entry(void)
{
    /* The boot ROM that the host interrupted can have masked them. */
    __enable_irq();
    port_start();
    stub_init();
    for (;;) {
        stub_poll();
    }
}

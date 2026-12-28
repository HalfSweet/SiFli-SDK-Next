#include "components/cmsis/cm33.h"
#include "components/ble_controller/boot.h"

#ifndef SOC_BF0_LCPU
#error Build the controller hook for the LCPU
#endif

extern const uint32_t vendor_patch[];

/* The LCPU ROM calls this once. Return to the ROM to start the controller. */
void sf57_patch_entry(void)
{
    volatile sf57_boot_message_t *const msg = (void *)0x2a07fc00;
    if (msg->request != SF57_BOOT_REQUEST) {
        return;
    }
    __DMB();
    uint32_t challenge = msg->challenge;
    msg->cpuid = SCB->CPUID;
    msg->vtor = SCB->VTOR;
    ((void (*)(void))((uintptr_t)vendor_patch | 1u))();
    msg->response = sf57_reply(challenge);
    __DMB();
    msg->completed = SF57_BOOT_DONE;
    __DSB();
}

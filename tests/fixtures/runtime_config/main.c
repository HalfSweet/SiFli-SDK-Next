#include "components/runtime/api.h"
#include "local_config.h"
#include <stdint.h>

#ifdef TEST_FREERTOS
#include "FreeRTOS.h"
#define IDLE_BYTES (configMINIMAL_STACK_SIZE * sizeof(StackType_t))
#else
#include "rtx_os.h"
#define IDLE_BYTES OS_IDLE_THREAD_STACK_SIZE
#endif

/* Keep the application's view of both headers observable in the ELF. */
const volatile uint32_t app_idle_bytes = IDLE_BYTES;
const volatile uint32_t app_local_bytes = LOCAL_BYTES;
extern uint8_t local_pool[];

int sf_app_main(void)
{
    return app_idle_bytes + local_pool[app_local_bytes - 1];
}

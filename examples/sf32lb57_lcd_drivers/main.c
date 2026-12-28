#include "components/boards/sf32lb57-lcd/runner.h"
#include "components/log/log.h"
#include "components/output/output.h"
#include "components/pulse/pulse.h"
#include "components/runtime/api.h"
#include "components/runtime/time.h"

#include "FreeRTOS.h"
#include "task.h"

extern const sf_pulse_t app_pulses[];
extern const uint32_t app_pulse_count;

static StaticTask_t worker_tcb;
static StackType_t worker_stack[512];
enum { WORKER_OK = 1, WORKER_FAILED = 2 };

static bool exercise(const sf_pulse_t *pulse)
{
    if (!sf_output_open(pulse->pin)) {
        return false;
    }
    for (uint32_t edge = 0; edge < 2 * pulse->cycles; ++edge) {
        bool high = (edge % 2) == 0;
        if (!sf_output_write(pulse->pin, high)) {
            return false;
        }
        /* Let the other task update its bit in the same AW9523 register. */
        sf_sleep_ms(high ? pulse->high_ms : pulse->low_ms);
        bool actual;
        if (!sf_output_latch(pulse->pin, &actual) || actual != high) {
            return false;
        }
        if (pulse->trace && (high || !pulse->rising_only)) {
            char line[] = "P0=0\n";
            line[1] = (char)('0' + pulse->pin);
            line[3] = high ? '1' : '0';
            if (sf_uart_write_string(sf32lb57_lcd_runner_console(), line, 50) != SF_OK) {
                return false;
            }
        }
    }
    SF_LOGD("led", "P%u verified %u levels", (unsigned)pulse->pin, (unsigned)(2 * pulse->cycles));
    return true;
}

static void worker(void *parent)
{
    bool ok = exercise(&app_pulses[1]);
    xTaskNotify(parent, ok ? WORKER_OK : WORKER_FAILED, eSetValueWithOverwrite);
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

int sf_app_main(void)
{
    if (app_pulse_count != 2 || !sf_log_set_tag_level("led", SF_LOG_DEBUG) ||
        !xTaskCreateStatic(worker, "led", 512, xTaskGetCurrentTaskHandle(), tskIDLE_PRIORITY + 1,
                           worker_stack, &worker_tcb)) {
        return 1;
    }
    bool ok = exercise(&app_pulses[0]);
    /* Wait even on failure so the BSP can safely restore both pins. */
    uint32_t result;
    const sf_pulse_t *pulse = &app_pulses[1];
    uint32_t timeout_ms = pulse->cycles * (pulse->high_ms + pulse->low_ms) + 2000;
    if (xTaskNotifyWait(0, UINT32_MAX, &result, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return 1;
    }
    return ok && result == WORKER_OK ? 0 : 1;
}

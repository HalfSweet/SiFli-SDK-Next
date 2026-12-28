/* SF32LB57 HCPU only. Called once during controller boot with LCPU in CPUWAIT.
 * See SiFli-SDK 32afb7f63, bf0_hal_{efuse,rcc}.c and bt_rf_fulcal.c. */
#include "calibration.h"
#include "ble_rf_cal.h"
#include "components/analog/internal.h"
#include <setjmp.h>
#include <string.h>
/* The RF port redirects vendor malloc/free calls. Include it last. */
#include "rf_port.h"

static struct {
    jmp_buf failure;
    uint32_t start;
    size_t used;
    uint32_t words[1536];
} cal;

/* Keep the vendor algorithm's temporary allocations local to one calibration.
 * The normal path consumes 4160 bytes. No heap or allocator symbols escape. */
void *rf_allocate(size_t bytes)
{
    size_t left = sizeof(cal.words) - cal.used * sizeof(uint32_t);
    HAL_ASSERT(bytes <= left);
    void *result = &cal.words[cal.used];
    cal.used += (bytes + 3u) / 4u;
    return result;
}

/* The vendor entry is void. Bound its wait loops and propagate failures to
 * the caller without returning incomplete calibration data to the ROM. */
_Noreturn void rf_abort(void)
{
    longjmp(cal.failure, 1);
}

void rf_check_deadline(void)
{
    HAL_ASSERT((uint32_t)(DWT->CYCCNT - cal.start) < 4000000u * SF57_CYCLES_US);
}

void rf_delay_us(unsigned us)
{
    rf_check_deadline();
    uint32_t start = DWT->CYCCNT;
    while ((uint32_t)(DWT->CYCCNT - start) < us * SF57_CYCLES_US) {
    }
}

void rf_reset(void)
{
    SET_BIT(hwp_lpsys_rcc->RSTR1, LPSYS_RCC_RSTR1_RFC);
    RF_WAIT(hwp_lpsys_rcc->RSTR1 & LPSYS_RCC_RSTR1_RFC);
    CLEAR_BIT(hwp_lpsys_rcc->RSTR1, LPSYS_RCC_RSTR1_RFC);
}

void rf_set_div(int div, int pdiv1, int pdiv2)
{
    HAL_ASSERT(div > 0 && pdiv1 == -1 && pdiv2 == -1);
    MODIFY_REG(hwp_lpsys_rcc->CFGR, LPSYS_RCC_CFGR_HDIV1, (uint32_t)div);
}

/* Only read the factory RF trim from bank 1. Programming is never enabled. */
int rf_read_trim(unsigned bits, void *data, unsigned size)
{
    HAL_ASSERT(bits == 256 && size == 20);
    hwp_efusec->CR = 1u << EFUSEC_CR_BANKSEL_Pos;
    SET_BIT(hwp_efusec->CR, EFUSEC_CR_EN);
    RF_WAIT(hwp_efusec->SR & EFUSEC_SR_DONE);
    hwp_efusec->SR = EFUSEC_SR_DONE;
    const uint32_t trim[] = {hwp_efusec->BANK1_DATA0, hwp_efusec->BANK1_DATA1,
                             hwp_efusec->BANK1_DATA2, hwp_efusec->BANK1_DATA3,
                             hwp_efusec->BANK1_DATA4};
    memcpy(data, trim, sizeof(trim));
    return sizeof(trim);
}

static bool calibrate(void)
{
    cal.start = DWT->CYCCNT;
    cal.used = 0;
    if (setjmp(cal.failure)) {
        return false;
    }
    bt_rf_cal();
    return true;
}

bool sf57_rf_calibrate(void)
{
    /* The vendor algorithm samples the RF loop with GPADC and enables the shared bandgap.
     * Hold the analog block so no GPADC conversion overlaps it. */
    sf_analog_guard_t guard;
    if (sf_analog_acquire(&guard, SF_GATE_GPADC) != SF_OK) {
        return false;
    }
    bool ok = calibrate();
    sf_analog_release(&guard);
    return ok;
}

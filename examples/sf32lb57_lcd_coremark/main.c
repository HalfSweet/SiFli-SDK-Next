#include "components/clock/clock.h"
#include "components/coremark/benchmark.h"
#include "components/runtime/api.h"

extern const uint32_t sf_coremark_iterations;

int sf_app_main(void)
{
    return sf_clock_set_hclk(240000000) == SF_OK && sf_coremark_run(sf_coremark_iterations) ? 0 : 1;
}

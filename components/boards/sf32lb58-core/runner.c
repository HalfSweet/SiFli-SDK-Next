#include "components/app_entry/runner.h"
#include "components/boards/sf32lb58-core/runner_io.h"

int sf_runner_start(void)
{
    return sf32lb58_core_runner_connect();
}

int sf_runner_finish(int status)
{
    return sf32lb58_core_runner_report(status);
}

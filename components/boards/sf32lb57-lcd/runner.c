#include "components/app_entry/runner.h"
#include "components/boards/sf32lb57-lcd/runner_io.h"

int sf_runner_start(void)
{
    return sf32lb57_lcd_runner_connect();
}

int sf_runner_finish(int status)
{
    return sf32lb57_lcd_runner_report(status);
}

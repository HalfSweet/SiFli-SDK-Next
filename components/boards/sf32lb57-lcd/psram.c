#include "components/app_entry/psram.h"
#include "components/psram/sf57.h"

/* The memory, its supply and its pads are inside the package. */
bool sf_app_prepare_psram(void)
{
    return sf57_psram_prepare();
}

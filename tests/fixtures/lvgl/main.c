#include "components/runtime/api.h"
#include "lvgl.h"

int sf_app_main(void)
{
    lv_init();
    lv_mem_monitor_t pool;
    lv_mem_monitor(&pool);
    /* The allocator reserves some space for bookkeeping inside LV_MEM_SIZE. */
    if (pool.total_size > LV_MEM_SIZE || LV_MEM_SIZE - pool.total_size > 8192U) {
        return -2;
    }
    if (lv_font_get_default() != LV_FONT_DEFAULT) {
        return -3;
    }
    /* Report the application header's value after checking the linked library. */
    return LV_MEM_SIZE;
}

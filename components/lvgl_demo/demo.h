#ifndef SF_LVGL_DEMO_H
#define SF_LVGL_DEMO_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Example widgets live on the display's active screen. */
typedef struct {
    lv_obj_t *bar;
    lv_obj_t *value;
} sf_lvgl_demo_t;

sf_lvgl_demo_t sf_lvgl_demo_create(lv_display_t *display, const char *interface_name);
void sf_lvgl_demo_level(sf_lvgl_demo_t *view, unsigned percent);

#ifdef __cplusplus
}
#endif

#endif

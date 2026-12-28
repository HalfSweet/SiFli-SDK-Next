#ifndef LV_CONF_H
#define LV_CONF_H

/* The two RGB565 scanout frames live in a separate LCDC-accessible PSRAM pool. */
#define LV_MEM_SIZE    (48U * 1024U)
#define LV_USE_OS      LV_OS_NONE
#define LV_COLOR_DEPTH 16

#define LV_USE_THEME_DEFAULT  0
#define LV_USE_THEME_SIMPLE   1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_28 1

/* Keep RGB888 for gradients and ARGB8888 for intermediate drawing layers. */
#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED         0
#define LV_DRAW_SW_SUPPORT_XRGB8888               0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_AL88                   0
#define LV_DRAW_SW_SUPPORT_I1                     0

#endif

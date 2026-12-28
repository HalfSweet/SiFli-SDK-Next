#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_MEM_SIZE    (64U * 1024U)
#define LV_USE_OS      LV_OS_NONE
#define LV_COLOR_DEPTH 16

/* The example runs from 256 KiB of SRAM. A theme refers to every widget, so
 * without one the linker keeps only the widgets in use. */
#define LV_USE_THEME_DEFAULT  0
#define LV_USE_THEME_SIMPLE   0
#define LV_USE_THEME_MONO     0
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_DEFAULT       &lv_font_montserrat_20

#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED         0
#define LV_DRAW_SW_SUPPORT_XRGB8888               0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_AL88                   0
#define LV_DRAW_SW_SUPPORT_I1                     0

#endif

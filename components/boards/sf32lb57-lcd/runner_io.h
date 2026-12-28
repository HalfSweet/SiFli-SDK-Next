#ifndef SF32LB57_LCD_RUNNER_IO_H
#define SF32LB57_LCD_RUNNER_IO_H

/* Internal serial protocol shared by the two SF32LB57-LCD runner adapters. */
int sf32lb57_lcd_runner_connect(void);
int sf32lb57_lcd_runner_report(int status);

#endif

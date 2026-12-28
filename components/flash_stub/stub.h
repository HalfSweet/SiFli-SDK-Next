#ifndef SF_FLASH_STUB_H
#define SF_FLASH_STUB_H

/* Serve one host over port.h. Call stub_poll() forever after stub_init(). */
void stub_init(void);
void stub_poll(void);

#endif

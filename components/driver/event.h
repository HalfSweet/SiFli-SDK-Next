#ifndef SF_DRIVER_EVENT_H
#define SF_DRIVER_EVENT_H

/* Callbacks run at interrupt priority 5. Signal a task or record progress.
 * HALF and FULL mark the first and second halves respectively. Finish
 * using each half before DMA crosses its next hardware boundary.
 * DONE and ERROR are terminal. Explicit cancellation returns silently. */
typedef enum {
    SF_DMA_DONE,
    SF_DMA_HALF,
    SF_DMA_FULL,
    SF_DMA_ERROR,
} sf_dma_event_t;

typedef void (*sf_dma_callback_t)(sf_dma_event_t event, void *user);

#endif

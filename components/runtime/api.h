#ifndef SF_RUNTIME_API_H
#define SF_RUNTIME_API_H

#ifdef __cplusplus
extern "C" {
#endif

/* Image entry after C initialization. */
__attribute__((noreturn)) void sf_entry(void);

/* Starts exactly one application, in main context or a scheduled task. */
__attribute__((noreturn)) void sf_runtime_start(void (*run)(void));

/* Supplied by the application. Returning ends this demonstration. */
int sf_app_main(void);

#ifdef __cplusplus
}
#endif

#endif

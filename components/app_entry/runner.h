#ifndef SF_APP_ENTRY_RUNNER_H
#define SF_APP_ENTRY_RUNNER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Optional link-time hooks for a test runner. Start runs at the handoff clock
 * after memory setup and before the scheduler. A nonzero result aborts startup.
 * Finish can run even if start was skipped or failed. It returns the final
 * debugger status after cleanup, or exits the simulator directly. */
int sf_runner_start(void);
int sf_runner_finish(int status);

#ifdef __cplusplus
}
#endif

#endif

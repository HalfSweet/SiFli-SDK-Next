#ifndef SF_POWER_LOCK_H
#define SF_POWER_LOCK_H

#ifdef __cplusplus
extern "C" {
#endif

/* Keep the HCPU clocks running while hardware works on its own. Holds nest and
 * need no owner. Both calls are safe in any context, including ISRs. Every
 * acquire needs exactly one release. A surplus release traps. */
void sf_power_acquire(void);
void sf_power_release(void);
/* Outstanding holds. A snapshot, stable only with interrupts masked. */
unsigned sf_power_holds(void);

#ifdef __cplusplus
}
#endif
#endif

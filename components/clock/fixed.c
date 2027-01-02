/* Cores that keep the clock of their handoff. */
#include "components/clock/clock.h"

extern const uint32_t sf_clock_handoff_hz; /* clock_hz in platform.yaml. */

uint32_t sf_clock_get_hz(sf_clock_id_t id)
{
    return (id == SF_CLOCK_DLL2 || id == SF_CLOCK_DLL3) ? 0 : sf_clock_handoff_hz;
}

sf_err_t sf_clock_set_hclk(uint32_t hz)
{
    return hz == sf_clock_handoff_hz ? SF_OK : SF_ERR_NOT_SUPPORTED;
}

sf_err_t sf_clock_attach(sf_clock_client_t *client)
{
    (void)client;
    return SF_OK;
}

void sf_clock_detach(sf_clock_client_t *client)
{
    (void)client;
}

sf_err_t sf_clock_refuse(void *user, const sf_clock_rates_t *next)
{
    (void)user;
    (void)next;
    return SF_ERR_BUSY;
}

sf_err_t sf_clock_acquire(sf_clock_id_t id, uint32_t hz)
{
    (void)id;
    (void)hz;
    return SF_ERR_NOT_SUPPORTED;
}

void sf_clock_release(sf_clock_id_t id)
{
    (void)id;
}

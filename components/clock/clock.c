#include "components/clock/clock.h"
#include "components/clock/hw.h"
#include "components/runtime/mutex.h"

static sf_mutex_t mutex;
static sf_clock_client_t *clients;
static unsigned dll2_users;
static bool dll2_started; /* By sf_clock_acquire. Otherwise it feeds the boot NOR. */
static unsigned dll3_users;
static bool dll3_started;

static bool lock(void)
{
    const uint32_t masked = sf_clock_hw_mask();
    if (!mutex.initialized) {
        (void)sf_mutex_init(&mutex);
    }
    sf_clock_hw_unmask(masked);
    return sf_mutex_take(&mutex, 60000);
}

uint32_t sf_clock_get_hz(sf_clock_id_t id)
{
    sf_clock_rates_t now;
    const uint32_t masked = sf_clock_hw_mask();
    sf_clock_hw_rates(&now);
    sf_clock_hw_unmask(masked);
    switch (id) {
    case SF_CLOCK_SYS:
        return now.sys_hz;
    case SF_CLOCK_HCLK:
        return now.hclk_hz;
    case SF_CLOCK_PCLK1:
        return now.pclk1_hz;
    case SF_CLOCK_PCLK2:
        return now.pclk2_hz;
    case SF_CLOCK_PERI:
        return 48000000;
    case SF_CLOCK_DLL2:
        return sf_clock_hw_dll2_hz();
    case SF_CLOCK_DLL3:
        return sf_clock_hw_dll3_hz();
    }
    return 0;
}

static const sf_clock_point_t *find(uint32_t hz)
{
    for (size_t i = 0; i < sf_clock_point_count; ++i) {
        if (sf_clock_points[i].hclk_hz == hz) {
            return &sf_clock_points[i];
        }
    }
    return NULL;
}

static sf_clock_rates_t rates_of(const sf_clock_point_t *point)
{
    const uint32_t hz = point->hclk_hz;
    return (sf_clock_rates_t){hz * point->hdiv, hz, hz >> point->pdiv1, hz >> point->pdiv2};
}

/* Timers run at the wrong rate from the switch until their apply, so everything is
 * ready before it. The points are copies, because a read of the NOR is slow. */
static void switch_to(const sf_clock_point_t *old, const sf_clock_point_t *next)
{
    const sf_clock_rates_t now = rates_of(next);
    const uint32_t masked = sf_clock_hw_mask();
    sf_clock_hw_switch(next, old->hclk_hz);
    for (sf_clock_client_t *c = clients; c; c = c->next) {
        if (c->apply) {
            c->apply(c->user, &now);
        }
    }
    sf_clock_hw_unmask(masked);
}

static sf_err_t change(sf_clock_point_t old, sf_clock_point_t next)
{
    sf_err_t err = sf_clock_hw_prepare_source();
    if (err != SF_OK) {
        return err;
    }
    const uint8_t supply = old.supply;
    /* Also for an equal one. The boot ROM chose the first. */
    if (next.supply >= supply && (err = sf_clock_hw_supply(next.supply)) != SF_OK) {
        return err;
    }
    if (next.source == SF_CLOCK_DLL1) {
        if (old.source == SF_CLOCK_DLL1) {
            /* Free the DLL. The crystal takes over with the same dividers. */
            sf_clock_point_t crystal = old;
            crystal.source = SF_CLOCK_HXT48;
            crystal.hclk_hz = 48000000 / old.hdiv;
            switch_to(&old, &crystal);
            old = crystal;
        }
        err = sf_clock_hw_start(&next);
        if (err != SF_OK) {
            next = *find(48000000);
        }
    }
    switch_to(&old, &next);
    if (next.supply < supply || err != SF_OK) {
        /* A supply that stays high costs power and nothing else. */
        (void)sf_clock_hw_supply(next.supply);
    }
    return err;
}

sf_err_t sf_clock_set_hclk(uint32_t hz)
{
    const sf_clock_point_t *next = find(hz);
    if (!next) {
        return SF_ERR_NOT_SUPPORTED;
    }
    if (!lock()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err = SF_OK;
    const uint32_t old_hz = sf_clock_get_hz(SF_CLOCK_HCLK);
    if (hz != old_hz || sf_clock_hw_needs_switch(next)) {
        const sf_clock_point_t *old = find(old_hz);
        const sf_clock_rates_t rates = rates_of(next);
        sf_clock_client_t *refused = clients;
        while (refused &&
               (!refused->prepare || (err = refused->prepare(refused->user, &rates)) == SF_OK)) {
            refused = refused->next;
        }
        /* This may read the eFuse, whose driver is a client too. */
        if (err == SF_OK && (err = sf_clock_hw_check()) == SF_OK) {
            err = old ? change(*old, *next) : SF_ERR_INVALID_STATE;
        }
        for (sf_clock_client_t *c = clients; c != refused; c = c->next) {
            if (c->finish) {
                c->finish(c->user);
            }
        }
    }
    sf_mutex_give(&mutex);
    return err;
}

sf_err_t sf_clock_attach(sf_clock_client_t *client)
{
    if (!lock()) {
        return SF_ERR_INVALID_STATE;
    }
    client->next = clients;
    clients = client;
    sf_mutex_give(&mutex);
    return SF_OK;
}

void sf_clock_detach(sf_clock_client_t *client)
{
    if (!lock()) {
        __builtin_trap();
    }
    for (sf_clock_client_t **at = &clients; *at; at = &(*at)->next) {
        if (*at == client) {
            *at = client->next;
            break;
        }
    }
    sf_mutex_give(&mutex);
}

sf_err_t sf_clock_refuse(void *user, const sf_clock_rates_t *next)
{
    (void)user;
    (void)next;
    return SF_ERR_BUSY;
}

sf_err_t sf_clock_acquire(sf_clock_id_t id, uint32_t hz)
{
    if ((id != SF_CLOCK_DLL2 && id != SF_CLOCK_DLL3) || !hz) {
        return SF_ERR_INVALID_ARG;
    }
    if (!lock()) {
        return SF_ERR_INVALID_STATE;
    }
    sf_err_t err;
    if (id == SF_CLOCK_DLL2) {
        const uint32_t now = sf_clock_hw_dll2_hz();
        err = now && now != hz ? SF_ERR_BUSY : SF_OK;
        if (!now) {
            err = sf_clock_hw_dll2_start(hz);
            dll2_started = err == SF_OK;
        }
        dll2_users += err == SF_OK;
    } else {
        const uint32_t now = sf_clock_hw_dll3_hz();
        err = now && now != hz ? SF_ERR_BUSY : SF_OK;
        if (!now) {
            err = sf_clock_hw_dll3_start(hz);
            dll3_started = err == SF_OK;
        }
        dll3_users += err == SF_OK;
    }
    sf_mutex_give(&mutex);
    return err;
}

void sf_clock_release(sf_clock_id_t id)
{
    if ((id != SF_CLOCK_DLL2 && id != SF_CLOCK_DLL3) || !lock()) {
        __builtin_trap();
    }
    if (id == SF_CLOCK_DLL2) {
        if (!dll2_users) {
            __builtin_trap();
        }
        if (!--dll2_users && dll2_started) {
            sf_clock_hw_dll2_stop();
            dll2_started = false;
        }
    } else {
        if (!dll3_users) {
            __builtin_trap();
        }
        if (!--dll3_users && dll3_started) {
            sf_clock_hw_dll3_stop();
            dll3_started = false;
        }
    }
    sf_mutex_give(&mutex);
}

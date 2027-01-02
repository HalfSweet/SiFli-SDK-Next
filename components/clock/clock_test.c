#include "components/clock/clock.h"
#include "components/clock/hw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
#define MHZ 1000000u

const sf_clock_point_t sf_clock_points[] = {
    {24 * MHZ, SF_CLOCK_HXT48, 2, 0, 4, SF_CLOCK_S0},
    {48 * MHZ, SF_CLOCK_HXT48, 1, 0, 4, SF_CLOCK_S0},
    {144 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S0},
    {240 * MHZ, SF_CLOCK_DLL1, 1, 1, 6, SF_CLOCK_S1},
};
const size_t sf_clock_point_count = 4;

/* Every step in order. S and s are the high and low supply, L locks the DLL, D and X
 * switch to it or to the crystal. The clients add a, b, !, x and y. */
static char steps[64];
static uint32_t hclk = 48 * MHZ, dll2, dll3;
static unsigned masked;
static bool dll_fails;
static bool on_hrc48;
static bool hxt_fails;

static void step(char c)
{
    const size_t n = strlen(steps);
    CHECK(n + 1 < sizeof(steps));
    steps[n] = c;
}

uint32_t sf_clock_hw_mask(void)
{
    return masked++;
}

void sf_clock_hw_unmask(uint32_t before)
{
    masked = before;
}

void sf_clock_hw_rates(sf_clock_rates_t *out)
{
    *out = (sf_clock_rates_t){hclk < 48 * MHZ ? 48 * MHZ : hclk, hclk, hclk / 2, hclk / 64};
}

sf_err_t sf_clock_hw_check(void)
{
    return SF_OK;
}

bool sf_clock_hw_needs_switch(const sf_clock_point_t *next)
{
    (void)next;
    return on_hrc48;
}

sf_err_t sf_clock_hw_prepare_source(void)
{
    CHECK(!masked);
    return hxt_fails ? SF_ERR_TIMEOUT : SF_OK;
}

sf_err_t sf_clock_hw_supply(sf_clock_supply_t supply)
{
    CHECK(!masked);
    step(supply == SF_CLOCK_S1 ? 'S' : 's');
    return SF_OK;
}

sf_err_t sf_clock_hw_start(const sf_clock_point_t *point)
{
    CHECK(!masked && hclk <= 48 * MHZ && point->source == SF_CLOCK_DLL1);
    step('L');
    return dll_fails ? SF_ERR_TIMEOUT : SF_OK;
}

void sf_clock_hw_switch(const sf_clock_point_t *point, uint32_t old_hz)
{
    CHECK(masked && old_hz == hclk);
    step(point->source == SF_CLOCK_DLL1 ? 'D' : 'X');
    hclk = point->hclk_hz;
    on_hrc48 = false;
}

uint32_t sf_clock_hw_dll2_hz(void)
{
    return dll2;
}

sf_err_t sf_clock_hw_dll2_start(uint32_t hz)
{
    dll2 = hz;
    return SF_OK;
}

void sf_clock_hw_dll2_stop(void)
{
    dll2 = 0;
}

uint32_t sf_clock_hw_dll3_hz(void)
{
    return dll3;
}

sf_err_t sf_clock_hw_dll3_start(uint32_t hz)
{
    dll3 = hz;
    return SF_OK;
}

void sf_clock_hw_dll3_stop(void)
{
    dll3 = 0;
}

static sf_err_t answer;

static sf_err_t prepare(void *user, const sf_clock_rates_t *next)
{
    CHECK(!masked && next->pclk1_hz <= 120 * MHZ);
    step(*(char *)user);
    return *(char *)user == 'a' ? answer : SF_OK;
}

static void apply(void *user, const sf_clock_rates_t *now)
{
    (void)user;
    CHECK(masked && now->hclk_hz == hclk);
    step('!');
}

static void finish(void *user)
{
    CHECK(!masked);
    step((char)(*(char *)user + 'x' - 'a'));
}

static void expect(uint32_t hz, sf_err_t err, uint32_t result, const char *order)
{
    memset(steps, 0, sizeof(steps));
    const sf_err_t got = sf_clock_set_hclk(hz);
    if (got != err || hclk != result || strcmp(steps, order)) {
        fprintf(stderr, "%u Hz: error %d, HCLK %u, steps %s, expected %s\n", (unsigned)hz, got,
                (unsigned)hclk, steps, order);
        exit(1);
    }
}

int main(void)
{
    /* The supply rises before HCLK and falls after it. The DLL locks unmasked. */
    expect(100 * MHZ, SF_ERR_NOT_SUPPORTED, 48 * MHZ, "");
    expect(48 * MHZ, SF_OK, 48 * MHZ, "");
    /* Direct SRAM boot on HRC48 must still switch to HXT48 on sf_clock_set_hclk(48M). */
    on_hrc48 = true;
    hxt_fails = true;
    expect(48 * MHZ, SF_ERR_TIMEOUT, 48 * MHZ, "");
    CHECK(on_hrc48);
    hxt_fails = false;
    expect(48 * MHZ, SF_OK, 48 * MHZ, "sX");
    CHECK(!on_hrc48);
    expect(48 * MHZ, SF_OK, 48 * MHZ, "");
    expect(240 * MHZ, SF_OK, 240 * MHZ, "SLD");
    expect(144 * MHZ, SF_OK, 144 * MHZ, "XLDs");
    expect(24 * MHZ, SF_OK, 24 * MHZ, "sX");

    /* The last attached client answers first. Only prepared ones finish. */
    char first = 'a', second = 'b';
    sf_clock_client_t a = {prepare, apply, finish, &first, NULL};
    sf_clock_client_t b = {prepare, apply, finish, &second, NULL};
    CHECK(sf_clock_attach(&a) == SF_OK);
    CHECK(sf_clock_attach(&b) == SF_OK);
    answer = SF_ERR_BUSY;
    expect(48 * MHZ, SF_ERR_BUSY, 24 * MHZ, "bay");
    answer = SF_OK;
    expect(240 * MHZ, SF_OK, 240 * MHZ, "baSLD!!yx");
    /* A DLL that does not lock leaves the crystal, and the clients follow. */
    dll_fails = true;
    expect(144 * MHZ, SF_ERR_TIMEOUT, 48 * MHZ, "baX!!LX!!syx");
    dll_fails = false;
    sf_clock_detach(&b);
    sf_clock_client_t fixed = {.prepare = sf_clock_refuse};
    CHECK(sf_clock_attach(&fixed) == SF_OK);
    expect(144 * MHZ, SF_ERR_BUSY, 48 * MHZ, "");
    sf_clock_detach(&fixed);
    sf_clock_detach(&a);
    expect(144 * MHZ, SF_OK, 144 * MHZ, "sLD");

    /* The last user stops a shared DLL, unless the boot NOR had it before. */
    CHECK(sf_clock_acquire(SF_CLOCK_HCLK, 48 * MHZ) == SF_ERR_INVALID_ARG);
    CHECK(sf_clock_acquire(SF_CLOCK_DLL2, 288 * MHZ) == SF_OK);
    CHECK(sf_clock_acquire(SF_CLOCK_DLL2, 240 * MHZ) == SF_ERR_BUSY);
    CHECK(sf_clock_acquire(SF_CLOCK_DLL2, 288 * MHZ) == SF_OK);
    sf_clock_release(SF_CLOCK_DLL2);
    CHECK(sf_clock_get_hz(SF_CLOCK_DLL2) == 288 * MHZ);
    sf_clock_release(SF_CLOCK_DLL2);
    CHECK(sf_clock_get_hz(SF_CLOCK_DLL2) == 0);
    dll2 = 288 * MHZ;
    CHECK(sf_clock_acquire(SF_CLOCK_DLL2, 288 * MHZ) == SF_OK);
    sf_clock_release(SF_CLOCK_DLL2);
    CHECK(sf_clock_get_hz(SF_CLOCK_DLL2) == 288 * MHZ);
    CHECK(sf_clock_acquire(SF_CLOCK_DLL3, 216 * MHZ) == SF_OK);
    CHECK(sf_clock_get_hz(SF_CLOCK_DLL3) == 216 * MHZ);
    sf_clock_release(SF_CLOCK_DLL3);
    CHECK(sf_clock_get_hz(SF_CLOCK_DLL3) == 0);
    return 0;
}

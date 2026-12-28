#include "components/cmsis/cm33.h"
#include "components/runtime/mutex.h"

bool sf_mutex_init(sf_mutex_t *mutex)
{
    if (!mutex || mutex->initialized || __get_IPSR()) {
        return false;
    }
    *mutex = (sf_mutex_t){.initialized = true};
    return true;
}

bool sf_mutex_take(sf_mutex_t *mutex, uint32_t wait_ms)
{
    return mutex && mutex->initialized && wait_ms <= 60000 && !__get_IPSR() &&
           sf_mutex_port_take(&mutex->port, wait_ms);
}

void sf_mutex_give(sf_mutex_t *mutex)
{
    if (mutex && mutex->initialized && !__get_IPSR()) {
        sf_mutex_port_give(&mutex->port);
    }
}

void sf_mutex_deinit(sf_mutex_t *mutex)
{
    if (mutex && mutex->initialized && !__get_IPSR()) {
        sf_mutex_port_deinit(&mutex->port);
        mutex->initialized = false;
    }
}

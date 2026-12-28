#include "components/cmsis/cm33.h"
#include "components/runtime/semaphore.h"

bool sf_sem_init(sf_sem_t *sem, uint32_t initial, uint32_t max)
{
    if (!sem || sem->initialized || !max || max > 65535 || initial > max || __get_IPSR()) {
        return false;
    }
    *sem = (sf_sem_t){.port = {.count = initial, .max = max}, .initialized = true};
    return true;
}

bool sf_sem_take(sf_sem_t *sem, uint32_t wait_ms)
{
    return sem && sem->initialized && wait_ms <= 60000 && !__get_IPSR() &&
           sf_sem_port_take(&sem->port, wait_ms);
}

bool sf_sem_give(sf_sem_t *sem)
{
    return sem && sem->initialized && sf_sem_port_give(&sem->port);
}

void sf_sem_deinit(sf_sem_t *sem)
{
    if (sem && sem->initialized && !__get_IPSR()) {
        sf_sem_port_deinit(&sem->port);
        sem->initialized = false;
    }
}

#include "components/flash/testing/fake_nor.h"
#include "components/flash/port.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

uint8_t *fake_nor;
uint32_t fake_displacement;
static int remaining = -1;

void fake_nor_reset(void)
{
    if (!fake_nor) {
        fake_nor = mmap(NULL, FAKE_NOR_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
        assert(fake_nor != MAP_FAILED);
    }
    memset(fake_nor, 0xff, FAKE_NOR_SIZE);
}

int fake_power_cycle(int (*run)(void *), void *context, int cut)
{
    fflush(NULL);
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        srand((unsigned)cut);
        remaining = cut;
        exit(run(context));
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
    return WEXITSTATUS(status);
}

/* Bytes that an operation completes. Losing the power leaves the others with
 * a random part of their bits changed. */
static uint32_t completed(uint32_t size)
{
    return remaining ? size : (uint32_t)rand() % size;
}

static uint8_t changed(bool complete)
{
    return complete ? 0xff : (uint8_t)(rand() >> 7);
}

static void finish(void)
{
    if (!remaining) {
        _exit(FAKE_POWER_LOST);
    }
    --remaining;
}

void sf_flash_port_read(uint32_t address, uint32_t *words, uint32_t size)
{
    assert(size && size <= SF_FLASH_CHUNK && !(size % 4) && address + size <= FAKE_NOR_SIZE);
    memcpy(words, fake_nor + address, size);
}

void sf_flash_port_program(uint32_t address, const uint32_t *words, uint32_t size)
{
    assert(size && !((address | size) % 4) && address % SF_FLASH_CHUNK + size <= SF_FLASH_CHUNK);
    const uint32_t end = completed(size);
    for (uint32_t i = 0; i < size; ++i) {
        fake_nor[address + i] &= ((const uint8_t *)words)[i] | (uint8_t)~changed(i < end);
    }
    finish();
}

void sf_flash_port_erase(uint32_t address)
{
    assert(!(address % 4096));
    const uint32_t end = completed(4096);
    /* A NOR can program cells before it clears them, so both values can remain. */
    for (uint32_t i = 0; i < 4096; ++i) {
        const uint8_t kept = fake_nor[address + i] & changed(i < end);
        fake_nor[address + i] = kept | changed(i < end);
    }
    finish();
}

void sf_flash_port_invalidate(uint32_t cpu_address, uint32_t size)
{
    (void)cpu_address;
    (void)size;
}

uint32_t sf_flash_port_displacement(void)
{
    return fake_displacement;
}

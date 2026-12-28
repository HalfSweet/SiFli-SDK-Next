#include <stddef.h>
#include <stdlib.h>

/* Mangled names for a 32-bit size_t (unsigned int in the Arm EABI). There are
 * no exceptions, so allocation failure is a fault. An application can replace
 * any of these. The other forms then use its replacement. */
#define WEAK __attribute__((weak))

WEAK void *_Znwj(size_t size)
{
    void *p = malloc(size ? size : 1);
    if (!p) {
        __builtin_trap();
    }
    return p;
}

WEAK void *_Znaj(size_t size)
{
    return _Znwj(size);
}

WEAK void _ZdlPv(void *p)
{
    free(p);
}

WEAK void _ZdaPv(void *p)
{
    _ZdlPv(p);
}

WEAK void _ZdlPvj(void *p, size_t size)
{
    (void)size;
    _ZdlPv(p);
}

WEAK void _ZdaPvj(void *p, size_t size)
{
    (void)size;
    _ZdaPv(p);
}

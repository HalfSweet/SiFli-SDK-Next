/* The Itanium C++ ABI entry points that compiled C++ can call without a C++
 * runtime library. The archive supplies only the members an image references. */

/* Firmware never exits. Static destructors have no time to run. */
void *__dso_handle;

int __aeabi_atexit(void *object, void (*destroy)(void *), void *dso)
{
    (void)object;
    (void)destroy;
    (void)dso;
    return 0;
}

int __cxa_atexit(void (*destroy)(void *), void *object, void *dso)
{
    (void)destroy;
    (void)object;
    (void)dso;
    return 0;
}

_Noreturn void __cxa_pure_virtual(void)
{
    __builtin_trap();
}

_Noreturn void __cxa_deleted_virtual(void)
{
    __builtin_trap();
}

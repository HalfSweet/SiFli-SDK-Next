# Runtime & Memory

SiFli SDK Next separates Cortex-M33 startup, execution runtimes, memory protection, external PSRAM bring-up, and dynamic allocation into composable components.

---

## Cortex-M33 Startup (`//components/startup`)

`components/startup` provides a [CMSIS-Core](hardware-and-silicon.md#cmsis-core--interrupt-tables-componentscmsis) startup path (`startup_cm33.c`) and linker script template (`firmware.ld.tpl`) shared by both Arm GCC and ATfE Clang.

### Reset Sequence

1. **`Reset_Handler`**: Disables interrupts, sets `PSP` to `__StackTop`, and arms Armv8-M hardware stack limit registers (`MSPLIM` and `PSPLIM`) to `__StackLimit`.
2. **`SystemInit`**: Points `SCB->VTOR` at the 256-entry, 1024-byte-aligned `__VECTOR_TABLE` and enables full access to CP10/CP11 when compiled with hard-float (`aapcs_vfp`). An image that executes from NOR on a core with an I-cache invalidates and enables it here, whether or not the image selects the [MPU](#memory-protection-unit--caches-componentsmpu). Code that changes NOR must invalidate the affected I-cache addresses.
3. **C Runtime Initialization (`sf_program_start`)**:
   - Copies `.data` via CMSIS `__copy_table_*` word counts.
   - Zeroes `.bss` via `__zero_table_*` while intentionally skipping `.heap (NOLOAD)` (`*(.sf_heap)`).
   - Initializes Picolibc Thread-Local Storage (`_init_tls(__tls_base)` and `_set_tls(__tls_base)`).
   - Calls `sf_prepare_memory()`, a weak hook that is empty by default. The standard entry uses it to open the [console](logging.md#uart-console) and prepare PSRAM, the MPU and the heap.
   - Runs the [static constructors](#c-applications) in `.preinit_array` and `.init_array`.
   - Transfers control to `_start()`, which defaults to `sf_entry()`.

### Standard entry and optional runners

[`components/app_entry/entry.c`](../components/app_entry/entry.c) implements `sf_prepare_memory()` and `sf_entry()` for images that select `app_entry`. The startup sequence is the same for a part and a board.

1. Open the [console](logging.md#uart-console) if the image has one. If the image uses PSRAM, call `sf_app_prepare_psram()` and then `sf_psram_init()`. Initialize the configured MPU and then the heap. Static constructors run after this step.
2. Call `sf_runner_start()` at the handoff clock. Its default implementation returns zero. A linked runner can check startup state or establish a test console here.
3. Start the runtime with `sf_runtime_start(run)`. Every runtime calls `sf_app_main()` with interrupts enabled. The application still runs at the handoff clock and can [change HCLK](clock.md#change-hclk). A custom entry starts with PRIMASK set.
4. On return or startup failure, pass the status to `sf_runner_finish(status)`. If the hook returns, the entry code stores its result in `sf_exit_status`, disables interrupts and waits in `__WFI()`. A console also prints the status of a startup failure. With the fault policy [`action: reset`](#fault-records-componentsfault), a startup failure raises a fault instead of waiting, so the chip resets. See [exit codes](architecture.md#exit-status-codes).

The [`minimal` example](../examples/minimal/) uses the standard entry on `sf32lb57gyd7n6` and requires only a debugger to read the final status. The [`direct` example](../examples/direct/) supplies its own bare-metal entry on `sf32lb52jud6` and owns the whole sequence after C initialization.

### Linker Layout Guarantees (`firmware.ld.tpl`)

- Declares explicit ELF `PHDRS` (`code`, `data`, `tls`) so GNU `ld` and LLVM `lld` emit consistent load permissions.
- Enforces `(__Vectors == ORIGIN(CODE))` with 1024-byte alignment.
- Places the [default heap](#default-heap) between static data and the main stack, which has a fixed size in that case. Without an automatic SRAM heap, the main stack takes the rest of the RAM. The link fails if fewer than `main_stack` bytes remain for the stack or fewer than 4096 bytes for the heap.
- Expands component-declared `@ROM_LISTS@` and `@RAM_LISTS@` into sorted word-aligned linker registries (`SORT_BY_NAME(._<name>.static.*)`).
- Places `.ramfunc` input sections at the start of `.data`, so startup copies them to SRAM. Use `__attribute__((section(".ramfunc"), noinline))` for a function that runs while the NOR it was loaded from is unavailable. Such a function must not call code or read constants outside SRAM.
- Weakly binds all system exceptions and external IRQs (from `components/cmsis/device_irqs.h`) to `Default_Handler`, which writes a [fault record](#fault-records-componentsfault). Any component or application can override a handler by defining `<Name>_IRQHandler`.
- Reserves the top **256 bytes** of each image's RAM as a retained window that startup neither loads nor clears. `__StackTop` and the initial stack pointer in vector 0 are its first address. The plan reports it as `images.<id>.retained`. Section `.sf_retained` in this window belongs to the fault record.

### C++ applications

List `*.cc` files in the `srcs` of a `cc_library`. Both compilers build them with `-fno-exceptions -fno-rtti -fno-threadsafe-statics`. The SDK provides no C++ standard library or headers, so include C headers such as `<stdint.h>` and define placement `operator new` in the application if it needs one. [`components/cxx`](../components/cxx/) supplies the ABI functions, `new` and `delete` that an image references. The [`cpp` example](../examples/cpp/) uses constructors, a heap object and a semaphore with all three runtimes.

- **Exceptions and RTTI** are unavailable. `throw`, `typeid` and a downcast with `dynamic_cast` do not compile.
- **Constructors** of static objects run once, at the handoff clock and with interrupts disabled, before `sf_entry()`. Objects with an `init_priority` come first, in that order. The others follow in definition order within a file and in an unspecified order between files. A constructor can allocate from the heap and initialize an `sf_mutex_t` or `sf_sem_t`. It must not wait, delay or call a kernel.
- **Destructors** of static objects never run, because firmware does not exit.
- **Function-local statics** have no guard against concurrent first use. Reach each one once before other tasks or interrupts can.
- **`thread_local`** needs ATfE. See [Thread-Local Storage](#picolibc--thread-local-storage-tls).
- **`new` and `delete`** use `malloc` and `free` and therefore the [default heap](#default-heap). An image without a heap fails to link. The same applies to `new` for a type aligned to more than 8 bytes. Use a static object or `sf_aligned_alloc()` instead. A failed `new` raises a [fault](#fault-records-componentsfault). Call `sf_malloc()` where the application can handle exhaustion.
- **BLE Host headers** ([`components/ble_host`](../components/ble_host/)) compile only as C. Keep GATT code in a `.c` file and call it from C++ through functions declared `extern "C"`.

An image with a custom entry can define `sf_prepare_memory()` with C linkage to set up memory that its constructors use. Define it in the source file with `sf_entry()` or in a `cc_library` with `alwayslink = True`. In a separate file of an ordinary library, the linker keeps the empty default without a message.

### Fault records (`//components/fault`)

Startup links [`components/fault`](../components/fault/fault.h) into every image. An exception or interrupt without a handler stores one 100-byte `sf_fault_record_t` with the exception number, `EXC_RETURN`, `CFSR`, `HFSR`, `MMFAR`, `BFAR`, the stack pointer, `r4`-`r11` and the stacked frame. `__builtin_trap()`, a failed FreeRTOS `configASSERT` and an RTX5 kernel error take the same path. MemManage, BusFault and UsageFault escalate to HardFault (exception 3) unless the application enables them, and `cfsr` identifies the cause.

- **Reading the record**: A debugger reads `sf_fault_record`. After a CPU reset, `sf_fault_last()` returns the record or `NULL`, and `sf_fault_clear()` discards it.
- **Incomplete frames**: When `cfsr` reports a stacking error (bits 4 or 12) or a stack limit violation (bit 20), ignore `frame`. `sp` and `exc_return` still identify the stack. Bit 2 of `exc_return` is set for a thread stack (`PSP`).
- **Reporting**: Define `sf_fault_report(record)` to send the record somewhere. It runs in the exception with interrupts masked, so it must poll its hardware and return. `sf_fault_print(record, write)` formats three lines for a polling `write`. The [`console`](logging.md#uart-console) component and the Lab and SF32LB57-LCD runners already define the hook and print the record, so define your own only in an image without them. [`sdk.py monitor`](logging.md#serial-monitor) adds the cause and the function names to the printed record.

By default the core then waits in `__WFI()`. Select a CPU reset in `product.yaml`. Define `sf_fault_reset()` to replace `NVIC_SystemReset()`.

```yaml
components:
  fault:
    policy: {action: reset}
```

The policy also applies when the [standard entry](#standard-entry-and-optional-runners) fails before `sf_app_main()`. An image whose `sf_app_main()` returns stops whatever the policy and the status.

`sf_fault_report()` and `sf_fault_reset()` have weak defaults. Define your own in a source file that is linked anyway, such as the one with `sf_app_main()`, or in a `cc_library` with `alwayslink = True`. The linker drops a file that contains only a hook from an ordinary library without a message, and the default stays in place.

The record survives a reset only if the ROM and [BL2](flash-and-boot.md#bl2-bootloader-componentsbootloader) leave the window alone. The default SF32LB57x XIP layout keeps the application's window at `0x2006fb00`, outside the ROM workspace and BL2 memory. An application whose RAM overlaps BL2, such as [`sf32lb57_lcd_flash`](../examples/sf32lb57_lcd_flash/ptab.overlay.yaml), loses the record. On SF32LB57-LCD the record survives `action: reset` and the runner prints it over the UART.

A wrong address does not always raise a fault. On SF32LB57-LCD, a read from `0x90000000` stalls the bus. The core then stops without a record and without the selected reset, and the debug link does not answer. Start the [watchdog](peripherals.md#watchdog) in a product that has to recover from this.

---

## Picolibc & Thread-Local Storage (TLS)

GCC 14.2.1 and ATfE Clang 23.1.0 use the same [prebuilt Arm sysroot](../toolchains/picolibc.bzl) with `-ftls-model=local-exec`. The [SDK installer](getting-started.md#what-the-installer-manages) provides **Picolibc 1.8.12** for all projects by default. To select a local installation in the [SF32LB57-LCD libc project](../examples/sf32lb57_lcd_libc/deps.MODULE.bazel), point `picolibc.local(path = ...)` at the directory containing `include/` and `lib/thumb/`. The [sysroot BUILD file](../toolchains/picolibc.BUILD.bazel) expects `libc.a` and `libm.a` under both `v8-m.main+fp/hard` and `v8-m.main/nofp` within `lib/thumb/`. The headers and libraries must implement the TLS interfaces below.

- **Startup / Bare-metal**: Uses the primary `.tdata`/`.tbss` block initialized in `sf_program_start()`.
- **FreeRTOS**: Built with `configUSE_PICOLIBC_TLS=1`, automatically allocating and switching a private TLS block per task.
- **CMSIS-RTX5**: Carves an aligned Picolibc TLS block from each thread stack (`components/rtx5/picolibc.patch`), calling `_init_tls()` on creation and `_set_tls()` on every context switch.
- **Application variables**: `thread_local` and `_Thread_local` need ATfE. The SDK's GCC uses emulated TLS, so the image normally fails to link with an undefined `_exit`. If the application defines `_exit`, all tasks share one copy of the variable.
- **Per-thread `errno`**: Works seamlessly under both compilers; GCC links Picolibc's `__PICOLIBC_ERRNO_FUNCTION=sf_errno_location` hook to resolve thread-local `errno` through `__aeabi_read_tp()`.

See [`examples/sf32lb57_lcd_libc/`](../examples/sf32lb57_lcd_libc/) for a multi-runtime test covering `.tdata`/`.tbss`, `strtol`/`ERANGE`, `setjmp`/`longjmp`, floating-point `snprintf`, and per-thread `errno` isolation.

---

## Execution Runtimes (`//components/runtime`)

Applications use the portable runtime interfaces. Set `images.<id>.runtime` in `product.yaml` to `freertos` (default), `baremetal` or `rtx5`. The image transition passes the resolved value to [`//components/runtime:backend`](../components/runtime/BUILD.bazel). The `//components/runtime:runtime` library and the embedded mutex port select the corresponding implementation.

| Header / Target | API | Contract |
| --- | --- | --- |
| `components/runtime/api.h` (`:api`) | `sf_entry()`, `sf_runtime_start(void (*run)(void))`, `sf_app_main()` | Entry orchestration and single-application startup |
| `components/runtime/time.h` (`:time`) | `sf_sleep_ms(uint32_t ms)` | Task or main-loop sleep (`0..60000` ms, tick-quantized) |
| `components/runtime/tick.h` (`:tick`) | `sf_runtime_tick_suspend()`, `sf_runtime_tick_resume(uint32_t elapsed_ms)` | Credits the kernel with time spent in [light sleep](power.md) |
| `components/runtime/mutex.h` (`:mutex`) | `sf_mutex_init`, `sf_mutex_take`, `sf_mutex_give`, `sf_mutex_deinit` | Non-recursive task-context mutex (`wait_ms <= 60000`, rejects ISRs); uses `pthread_mutex_t` on host tests |
| `components/runtime/semaphore.h` (`:semaphore`) | `sf_sem_init`, `sf_sem_take`, `sf_sem_give`, `sf_sem_deinit`, `sf_sem_can_block` | Counting semaphore with a maximum of 1 through 65535. Tasks take with `wait_ms <= 60000`. Tasks and ISRs give. |

### Waiting for an interrupt

A task takes an [`sf_sem_t`](../components/runtime/semaphore.h) that an interrupt handler gives. The task sleeps in between, and a give that arrives before the take is not lost.

```c
#include "components/runtime/semaphore.h"

static sf_sem_t done;

static void on_complete(void *user) /* Interrupt context. */
{
    sf_sem_give(user);
}

bool transfer_init(void)
{
    return sf_sem_init(&done, 0, 1);
}

bool transfer(void)
{
    sf_sem_take(&done, 0); /* Drop a completion that arrived after an earlier timeout. */
    return start_transfer(on_complete, &done) && sf_sem_take(&done, 100);
}
```

- Initialize a semaphore once in zero-initialized storage, before other code can reach it. `sf_sem_give` returns `false` when the count is already at its maximum.
- An ISR that gives must use NVIC priority 4 or a larger number. SDK drivers use 5.
- A nonzero wait needs interrupts enabled. `sf_sem_take` rejects ISRs and returns `false` on timeout. A wait of 0 polls.
- Before a scheduler starts, `sf_sem_take` consumes an available count and never waits. Remaining counts carry over to the scheduler.
- Once a scheduler has started, every take needs interrupts enabled and an unlocked scheduler, even with a wait of 0. Otherwise it returns `false` and leaves the count unchanged. Kernel waits are tick-quantized and can end up to one tick early.
- `sf_sem_can_block()` is true when another task can run during the wait. It is a constant `false` on bare metal, where `sf_sem_take` still sleeps until an interrupt.

A bare-metal application can also wait for its own condition with `sf_poll_until(ready, context, timeout_ms)` from [`components/delay`](../components/delay/delay.h). It tests the condition with interrupts masked before each sleep, so an ISR that sets the condition always ends the wait. The function owns SysTick for the duration of the call and leaves it stopped.

### Supported Backends

[Kernel sources](build-and-configuration.md#third-party-sources) are project-wide. The versions below are SDK defaults. A [FreeRTOS fork](../examples/freertos/deps.MODULE.bazel) must supply the non-secure Cortex-M33 port and support the SDK's [`FreeRTOSConfig.h`](../components/freertos/FreeRTOSConfig.h). The [RTX5 example](../examples/rtx/deps.MODULE.bazel) selects CMSIS and RTX5 independently. An RTX5 checkout must support the selected RTOS2 headers and SysTick source. Include [`picolibc.patch`](../components/rtx5/picolibc.patch) for a compatible unmodified kernel or preserve the equivalent TLS initialization and context switching in the fork.

- **FreeRTOS (`components/freertos`, default)**: FreeRTOS Kernel `11.2.0` (`ARM_CM33_NTZ/non_secure`), 1 kHz tick, 4 priorities, static-only allocation (`configSUPPORT_STATIC_ALLOCATION=1`, `configSUPPORT_DYNAMIC_ALLOCATION=0`), `configMAX_SYSCALL_INTERRUPT_PRIORITY=0x80`. `sf_runtime_start()` spawns the static `app` task (2 KiB stack, priority `tskIDLE_PRIORITY + 1`). `sf_mutex_t` supports pre-scheduler boot locking and lazily materializes a static FreeRTOS mutex once the scheduler runs.
- **CMSIS-RTX5 (`components/rtx5`)**: CMSIS-RTX `5.9.1`, 1 kHz tick, static-only allocation (`OS_DYNAMIC_MEM_SIZE=0`). `sf_runtime_start()` initializes the kernel and spawns a static `app` thread (2 KiB stack, `osPriorityNormal`). `sf_mutex_t` supports pre-kernel boot locking and lazily creates a static priority-inheriting `osMutexPrioInherit` mutex.
- **Bare-metal (`components/baremetal`)**: Enables interrupts and invokes `run()` directly on the main stack; `sf_sleep_ms()` and semaphore waits delegate to [`components/delay`](../components/delay/delay.h), which sleeps in `__WFI()` and wakes for every interrupt and millisecond without using the SysTick vector; `sf_mutex_t` tracks exclusive single-caller ownership without blocking.

### Idle

Every runtime executes `__WFI()` while it has nothing to run. The kernel tick keeps running and ends the wait every millisecond. Any enabled interrupt ends it earlier. All clocks stay on. [Light sleep](power.md) stops them and is always an explicit call.

- **FreeRTOS** sleeps in a weak `vApplicationIdleHook()`. Define the function to replace it, and never block in it. To keep the core busy while idle, set `configUSE_IDLE_HOOK` to `0` in the image's [FreeRTOS header](#kernel-configuration-per-image). Give application tasks a priority above `tskIDLE_PRIORITY`. A task that shares the idle priority can wait for the next tick after an interrupt readies it.
- **RTX5** sleeps in a weak `osRtxIdleThread()`. Define the function to replace it. It must never return or block.
- **Bare metal** sleeps inside `sf_sleep_ms()`, `sf_sem_take()` and `sf_poll_until()`.

The wait relies on SysTick counting HCLK during `__WFI()`. SF32LB57-LCD keeps correct time with all three runtimes, and SF32LB52-LCD with FreeRTOS. Bare metal and RTX5 are not tested on SF32LB52. If kernel time stops while an application is idle, use `configUSE_IDLE_HOOK 0` with FreeRTOS or a busy `osRtxIdleThread()` with RTX5. On bare metal, delays and timeouts then never expire. Remove `__WFI()` from `wait_tick()` in [`components/delay/systick.c`](../components/delay/systick.c) to poll the counter instead.

### Kernel configuration per image

Pick the runtime in `product.yaml` or a [preset](build-and-configuration.md#project-presets). Select its configuration header in the image's `BUILD.bazel`. This lets two images share one upstream kernel while using different stack sizes. The kernel, its SDK adapter and all users of the native headers receive the same configuration within each image.

For example, create a standalone [SF32LB57-LCD libc project](../examples/sf32lb57_lcd_libc/BUILD.bazel) with `sdk.py init ../my_libc --example sf32lb57_lcd_libc`. To adjust the FreeRTOS idle task stack, add `config/FreeRTOSConfig.h` with the following contents. FreeRTOS measures this size in stack words.

```c
#pragma once
#include "components/freertos/FreeRTOSConfig.h"

#undef configMINIMAL_STACK_SIZE
#define configMINIMAL_STACK_SIZE 256
```

Keep the project's `:check` target. Add a header library and replace the existing `firmware_application` call in `BUILD.bazel`.

```starlark
cc_library(
    name = "kernel_config",
    hdrs = ["config/FreeRTOSConfig.h"],
    strip_include_prefix = "config",
    visibility = ["//visibility:public"],
    deps = ["@sifli_sdk//components/freertos:defaults"],
)

firmware_application(
    plan = PLAN,
    app = firmware_image(
        deps = [":check"],
        configs = {"freertos": ":kernel_config"},
    ),
)
```

For RTX5, set `images.app.runtime` to `rtx5`. Use `config/RTX_Config.h` in `hdrs`, `@sifli_sdk//components/rtx5:defaults` in `deps` and `configs = {"rtx5": ":kernel_config"}` on the image. The RTX5 template uses guarded defaults. Set the idle stack size in bytes **before** including the defaults.

```c
#pragma once
#define OS_IDLE_THREAD_STACK_SIZE 1024
#include "components/rtx5/RTX_Config.h"
```

Use the `:defaults` target when extending the SDK header. Depending on the kernel's `:headers` target from its own configuration library creates a dependency cycle. Omit the image's configuration key to use the SDK defaults directly. A full replacement header must preserve the requirements of the selected port.

The header controls how the selected sources compile. If an option needs extra source files, supply a [custom `build_file`](build-and-configuration.md#third-party-sources) with the source selection. For example, enabling FreeRTOS software timers requires adding `timers.c` to the [kernel source list](../components/freertos/kernel.BUILD.bazel).

- **FreeRTOS** uses a 1 kHz tick, static tasks and mutexes, task delays, scheduler state queries and Picolibc TLS. Keep the clock, interrupt priority and Cortex-M33 settings consistent with the [SDK header](../components/freertos/FreeRTOSConfig.h). `sf_sem_t` uses counting semaphores. The BLE host also uses task handles.
- **RTX5** uses `OS_TICK_FREQ=1000`, `OS_DYNAMIC_MEM_SIZE=0` and `OS_TIMER_THREAD_STACK_SIZE=0`. The [SDK header](../components/rtx5/RTX_Config.h) includes `rtx/RTX_Config.h` from the selected kernel's [`config` target](../components/rtx5/kernel.BUILD.bazel). Preserve per-thread TLS support in the kernel and allow stack space for it.

---

## Memory Protection Unit & Caches (`//components/mpu`)

`components/mpu` enforces an Armv8-M memory map and L1 cache policy across the entire HCPU core.

### Configuration (`product.yaml`)

```yaml
components:
  mpu:
    core:
      data_cache: true
```

- Claims exclusive ownership of `<core>_mpu` (`hcpu_mpu`).
- Required whenever `psram` is configured (and requires `app_entry`).
- [The memory planner](../tools/memory_plan.py) combines the SoC profile's `mpu.sram` windows with the XIP NOR window and PSRAM ranges when present. It coalesces adjacent ranges with identical attributes and checks alignment to 32 bytes, disjoint ranges and slot capacity. The [SF32LB57x HCPU profile](../components/soc/sf32lb57x/platform.yaml) provides 12 MPU slots. A `write_back` pool requires `data_cache: true`.

### Attributes & API (`components/mpu/mpu.h`)

| Attribute | Caching & Shareability | Permissions | Typical Region |
| --- | --- | --- | --- |
| `SF_MPU_SRAM` | Outer-shareable, uncached | Read/Write, Executable | Internal HP/LP SRAM & IPC rings |
| `SF_MPU_WRITE_BACK` | Private, write-back | Read/Write, Execute-Never | Cached external PSRAM heaps |
| `SF_MPU_UNCACHED` | Outer-shareable, uncached | Read/Write, Execute-Never | DMA-accessible PSRAM pools |
| `SF_MPU_NOR` | Write-through | Read-Only, Executable | XIP NOR flash |

Public functions: `sf_mpu_validate(regions, count, slots)` (host-testable), `sf_mpu_init()` (called automatically by `app_entry` with the D-cache disabled; restores the I-cache when any `SF_MPU_NOR` region is mapped and enables D-cache when `sf_mpu_dcache` is true), and `sf_mpu_ready()`.

---

## External PSRAM (`//components/psram`)

`components/psram` initializes board-declared external PSRAM devices during single-threaded cold start (before `sf_mpu_init()` and `sf_mem_init()`).

### Configuration (`product.yaml`)

```yaml
components:
  psram:
    primary:
      controller: mpi1
```

The PSRAM instance claims the controller (`mpi1`) and reserves the physical bank. The [SF32LB57-LCD profile](../components/boards/sf32lb57-lcd/board.yaml) supplies a qualified driver, memory region, clock and DMA access policy. The concrete SiP part establishes the installed capacity. The SF57 driver targets the SF32LB57x HCPU.

An image using `app_entry` with PSRAM links one implementation of [`bool sf_app_prepare_psram(void)`](../components/app_entry/psram.h). The [SF32LB57-LCD example](../examples/sf32lb57_lcd_psram/BUILD.bazel) adds `@sifli_sdk//components/boards/sf32lb57-lcd:psram` to its dependencies. The entry completes these steps before enabling the MPU and D-cache.

1. The [SF32LB57-LCD hook](../components/boards/sf32lb57-lcd/psram.c) calls [`sf57_psram_prepare()`](../components/psram/sf57.h) at the 48 MHz handoff clock. The driver reads the PSRAM type from the package ID, prepares the disabled MPI1 controller with a 288 MHz DLL2 source and waits for the 1.8 V supply.
2. The driver routes the SiP pads SA00–SA12 for this type. Pads that the memory leaves open keep their boot routing, input and pulls. A board with one of the [supported packages](hardware-and-silicon.md#package-limits-for-sf32lb57-boards) needs no wiring of its own.
3. `sf_psram_init()` initializes the 16 MiB PSRAM at `0x60000000` with a 144 MHz DDR clock. It calibrates delay taps, configures the latency, checks the density, enables AHB access and the watchdog, and runs a destructive address-line probe with D-cache disabled.

If preparation fails, the entry skips the memory probe. Either preparation or initialization failure stops startup with status `8`.

### PSRAM Types

One SF32LB57 part number can contain memories of different makers. Bits 5:4 of the package ID (`PKGID` in eFuse, copied to `HPSYS_CFG` `IDR.PID`) hold the type of the PSRAM on MPI1. The same image runs with both types.

| Type | Protocol | CS, CLK and DQS | `sf_psram_info_t.id` | Tested on hardware |
| --- | --- | --- | --- | --- |
| `0` | Xccela, fixed latency | SA12, SA11, SA09 | MR1 in the low byte, MR2 in the high byte | No. The [emulation test](../tests/sf32lb57_lcd_test.py) checks the pads and the commands |
| `1` | HyperBus (Winbond), variable latency | SA05, SA07, SA12 | ID0 | SF32LB57-LCD |

Preparation fails for types `2` and `3`.

### API (`components/psram/psram.h`)

```c
bool sf_psram_init(void);
bool sf_psram_ready(void);
const sf_psram_info_t *sf_psram_info(const char *name);
```

`sf_psram_info_t` exposes `name`, `base`, `size`, `clock_hz`, `controller`, and `id`.

---

## Multi-Pool TLSF Heap & Libc Allocator (`//components/memory`)

`components/memory` combines a **TLSF** O(1) allocator, declarative multi-region heap planning, DMA master accessibility enforcement, and full Picolibc `malloc` interposition.

The [SF32LB57-LCD memory example](../examples/sf32lb57_lcd_memory/deps.MODULE.bazel) selects the SDK heap's TLSF implementation. LVGL has its own built-in allocator. The [SDK patch](../components/memory/tlsf.patch) removes the firmware dependency on `stdout` for diagnostics and preserves `max_align_t` alignment when `realloc` moves a block. Keep both behaviors in a fork or include the patch explicitly for compatible [archives and checkouts](build-and-configuration.md#third-party-sources).

### Default Heap

Every image with the [standard entry](#standard-entry-and-optional-runners) has a heap, so `malloc`, `sf_malloc` and C++ `new` work without any configuration. The heap takes the SRAM that static data and the main stack leave free. Its size is known after linking, and `sf_mem_get_region_stats("heap", &stats)` reports the usable bytes as `capacity`. An image that never allocates pays about 1.3 KiB of code for the allocator.

The image key `main_stack` sets the bytes that stay reserved for the main stack.

| Image | Default `main_stack` | Use of the main stack |
| --- | --- | --- |
| Bare-metal with an automatic SRAM heap | 16384 | `sf_app_main()` and interrupts |
| FreeRTOS or RTX5 with an automatic SRAM heap | 4096 | Startup, static constructors and interrupts |
| Without an automatic SRAM heap | 2048, a minimum | The stack also takes the RAM that remains |

The default never exceeds a quarter of the image's RAM. `MSPLIM` guards the lower end of the stack, so an overflow raises a [fault](#fault-records-componentsfault) before it reaches the heap. Raise the value for deep calls or large local arrays in a bare-metal application.

```yaml
images:
  app:
    core: hcpu
    runtime: baremetal
    main_stack: 32768
    components:
      startup: {}
      app_entry: {}
```

Any SRAM heap in the image's `memory` component replaces the default. Give it a byte count for a fixed size, or set `memory: {heap: {enabled: false}}` for an image without an SRAM heap. Heaps in PSRAM leave the default heap in place and need a name other than `heap`. The heaps in `product.yaml` decide this, so a product whose [preset](build-and-configuration.md#project-presets) moves its only SRAM heap to PSRAM declares both heaps. An image with a custom entry gets no heap unless it configures one and calls `sf_mem_init()`.

### Declaring Heaps (`product.yaml`)

```yaml
components:
  memory:
    internal:
      size: 32768
      region: sram
    external:
      size: auto
      region: primary
      allocator: external
      cache: write_back
    scratch:
      size: 1048576
      region: primary
      allocator: external
      cache: write_back
    display:
      size: 1048576
      region: primary
      cache: uncached
      masters: [gpdma1]
      reserved: true
```

#### Heap Properties

- **`size`**: Byte count (`4096`..`1 GiB`, 8-byte aligned; 32-byte aligned on PSRAM) or `"auto"` (default), which takes the rest of the SRAM or PSRAM bank. Each bank and the SRAM of an image can have one automatic heap.
- **`region`**: `"sram"` (allocates static storage in `.sf_heap`, default `cache: uncached`) or an active `psram` instance name (default `cache: write_back`).
- **`allocator`**: Optional allocator group name. Multiple regions sharing an `allocator` name share a single TLSF instance (allowing `sf_realloc` to move between them) and must agree on `cache`, `masters`, and `reserved`.
- **`cache`**: `write_back` or `uncached`. Cached regions cannot declare DMA `masters`.
- **`masters`** lists the DMA masters permitted for an uncached region. Internal SRAM inherits the HCPU grant for `hp_sram` automatically. SF32LB52 grants `dmac1`, `extdma` and `ezip` on internal SRAM. SF32LB57 allows `gpdma1`, `lcdc` and `ezip` on internal SRAM. SF32LB57-LCD also permits each of these masters for explicitly selected uncached pools in `mpi1_psram`. A framebuffer pool can request only `lcdc` and remain unavailable to general DMA clients.
- **`reserved`**: Requires `masters`. Prevents general `sf_malloc()` / `malloc()` calls from draining dedicated DMA buffers; reachable only via `SF_MEM_DMA`, `sf_malloc_dma()`, or `sf_malloc_from()`.

### Allocation & Diagnostics API (`components/memory/memory.h`)

Capabilities: `SF_MEM_DEFAULT`, `SF_MEM_INTERNAL`, `SF_MEM_EXTERNAL`, `SF_MEM_DMA`, `SF_MEM_CACHEABLE`.

```c
void *sf_malloc(size_t size);
void *sf_malloc_caps(size_t size, uint32_t caps);
void *sf_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void *sf_calloc(size_t count, size_t size);
void *sf_malloc_from(const char *allocator, size_t size);
void *sf_malloc_dma(size_t size, uint32_t caps, uint32_t master);
void *sf_realloc(void *ptr, size_t size);
void  sf_free(void *ptr);
size_t sf_malloc_usable_size(const void *ptr);

bool sf_mem_get_stats(sf_mem_stats_t *out);
bool sf_mem_get_region_stats(const char *name, sf_mem_stats_t *out);
bool sf_mem_get_allocator_stats(const char *allocator, sf_mem_stats_t *out);
bool sf_mem_check(void);
```

- All calls are serialized via `sf_mutex_t` (task/boot context only).
- `sf_realloc()` stays within the block's original allocator and preserves `max_align_t` alignment when moving.
- `components/memory/libc.c` overrides Picolibc `malloc`, `calloc`, `realloc`, `reallocf`, `free`, `cfree`, `memalign`, `aligned_alloc`, `posix_memalign`, `malloc_usable_size`, and `mallinfo`.

### DMA Access Validation (`components/memory/regions.h`)

Available even without initializing the dynamic heap:

```c
uintptr_t sf_mem_master_address(uint32_t master, const void *ptr, size_t size, bool write);
bool sf_mem_master_accessible(uint32_t master, const void *ptr, size_t size, bool write);
bool sf_mem_dma_accessible(const void *ptr, size_t size, bool write);
```

The [DMA driver](drivers.md#dma-channels-componentsdma) checks every buffer against the generated `sf_mem_dma_spans[]` table before programming hardware. A buffer must fit within one grant. Application RAM is readable and writable, the image's code and constants are readable, and a granted uncached PSRAM pool becomes available when its driver reports readiness.

Pass ordinary CPU pointers to every driver. `sf_mem_master_address` returns the address the bus master uses for a granted range, or zero. The HCPU executes from NOR through a C-bus window, at `0x12000000` for MPI2 or `0x14000000` for MPI3. DMA and LCDC read the same bytes through the S-bus alias at `0x62000000` or `0x64000000`. Each generated grant carries that offset, and the DMA, EXTDMA and LCDC ports apply it when they program an address. `const` tables and images therefore work as DMA sources in both [boot modes](build-and-configuration.md#select-the-boot-mode).

The grant covers the application's own code partition and never permits writes. Other flash partitions, raw S-bus pointers and cached PSRAM stay inaccessible. Code that [programs or erases NOR](storage.md#while-the-nor-is-busy) must first stop every transfer that reads from it, including synchronous copies running in other tasks, because the flash returns no data during either operation. While the application runs from the `ota` slot, this also applies before a read through the flash, settings, file or update API, because each command suspends the address alias of that slot. No driver enforces this rule, since the transfers can belong to DMA channels and display layers with different owners. A board enables flash reads by listing the masters for its NOR region under `dma_masters` in [`board.yaml`](../components/boards/sf32lb57-lcd/board.yaml). The alias follows the vendor memory map. Bandwidth and display underrun while the CPU executes from the same flash have not been measured on a board.

`SF_MEM_DMA` selects the image’s primary DMA engine. For `sf_malloc_dma` or `sf_mem_master_accessible`, the C names `SF_MEM_MASTER_DMAC1` and `SF_MEM_MASTER_GPDMA1` refer to that same bit. Use the target-specific name in YAML.

# Peripheral Drivers

Drivers use caller-owned buffers and bounded static storage. Each API defines the type its clients use. A UART client takes an `sf_uart_handle_t`. An I²C sensor driver can borrow a `const sf_i2c_device_t *` containing the bus handle, address and transfer rate.

See [HCPU peripheral coverage](peripherals.md#driver-coverage) for the supported controllers and family differences. The dedicated guides cover [timer inputs and encoders](capture.md), [advanced PWM](atim.md), [clock measurement and RTC](timekeeping.md), [analog inputs](analog.md), [audio](audio.md) and [SD cards](peripherals.md#sd-memory-cards).
The [SF32LB57-LCD display guide](display.md) covers QSPI transfers, continuous DPI scanout and the LVGL display API.

### Resource ownership

The build checks the resources declared in component contracts. For example, a `dma` instance claims a particular channel, and a `spi_master` instance claims the selected controller. `sdk.py plan --json <product>` lists these claims under `owners`.

Code that opens hardware directly in C owns its wiring and lifecycle. List the controllers it opens in `images.<id>.peripherals`, for example `peripherals: [uart1, i2c1]`. With this list, the build reports conflicts with other owners and rejects an image that links the driver of an undeclared controller. See [Controllers opened in C](build-and-configuration.md#controllers-opened-in-c) for the rules and the controllers they cover.

The build cannot infer pad selections or attached devices from C calls. Account for all users of the same physical pins, especially when one core configures a resource another core might use.

---

## Core Driver Framework (`//components/driver`)

### Status Codes (`components/driver/error.h`)

All typed drivers return `sf_err_t`:

- `SF_OK` — Operation succeeded.
- `SF_ERR_INVALID_ARG` — Null pointer, out-of-range size, unsupported clock/mode, or invalid address.
- `SF_ERR_INVALID_STATE` — Closed handle, uninitialized pool, or invalid lifecycle transition.
- `SF_ERR_BUSY` — Resource claimed, transfer active, or pool exhausted.
- `SF_ERR_TIMEOUT` — Lock contention exceeded `wait_ms` (`0..SF_DRIVER_MAX_WAIT_MS` = 60,000 ms) or the hardware did not finish within its own limit.
- `SF_ERR_IO` — Bus, framing, overrun, or DMA hardware error.
- `SF_ERR_NACK` — Unacknowledged I²C address or data byte.
- `SF_ERR_NO_MEM` — Storage for a driver resource, such as a mutex, is unavailable.
- `SF_ERR_NOT_SUPPORTED` — Unsupported controller port or feature.
- `SF_ERR_NOT_FOUND` — No entry has the requested name, such as a [NOR partition](storage.md#partitions).

### Async Events (`components/driver/event.h`)

```c
typedef enum {
    SF_DMA_DONE,
    SF_DMA_HALF,
    SF_DMA_FULL,
    SF_DMA_ERROR,
} sf_dma_event_t;

typedef void (*sf_dma_callback_t)(sf_dma_event_t event, void *user);
```

- Callbacks execute in interrupt context at **NVIC priority 5**. Signal a task or update state; never invoke blocking driver or logging APIs from a callback.
- One-shot transfers deliver `SF_DMA_DONE` or `SF_DMA_ERROR` once.
- Circular transfers require an even number of bytes, or of words for PTM1, and alternate `SF_DMA_HALF` and `SF_DMA_FULL` until `SF_DMA_ERROR` or explicit cancellation (which returns silently).

### Synchronous waits

Under a running RTOS scheduler the synchronous calls below sleep the calling task where the table says so. On bare metal and before the scheduler starts, the same calls poll and return the same error codes. Other tasks run during the sleep, so protect data they share with a mutex.

Once the scheduler runs, a call that takes a driver lock works only from a task with interrupts unmasked and the scheduler not suspended. Anywhere else it fails without starting a transfer. It returns `SF_ERR_TIMEOUT` or `SF_ERR_BUSY`, or `SF_ERR_INVALID_STATE` for an LCDC or SD call from an interrupt. A task that has already started a transfer on its DMA lease or an asynchronous LCDC write can still wait for it with interrupts masked or the scheduler suspended. That wait polls.

| Operation | Under an RTOS | Limit |
| --- | --- | --- |
| `sf_dma_wait`, `sf_dma_copy`, SPI with `.dma = true`, `sf_uart_write_dma` | Sleeps until the channel interrupt | 100 ms without progress, then a final poll |
| I²C reads and writes | Sleeps until STOP or an error | 50 ms without a data byte, then an abort |
| `sf_lcdc_write_rgb565`, `sf_lcdc_wait`, DPI present and frame waits | Sleeps until the end of the stream or scan | The computed transfer or scan time plus a margin, then a final poll |
| `sf_sdcard_read`, `sf_sdcard_write` | Sleeps between the data command and the end of each block | 600 ms, past the 500 ms card timeout, then a final poll |
| UART and SPI without DMA, LCDC commands, SD commands, extended DMA, I2S and PDM frames | Polls | Bounded for the slowest supported rate at any HCLK |

The interrupt only wakes the task. For every operation except I²C the task then reads the hardware status itself, so a missed or spurious interrupt costs time and never changes the result. I²C moves each byte in its interrupt handler and returns `SF_ERR_TIMEOUT` if the interrupt never arrives. In every case the driver stops the hardware before it returns the buffer.

Use the polling form of a driver for a few bytes at a high clock, where a context switch costs more than the transfer. The sleeping waits follow the interrupt setup of the vendor HAL and have not been qualified on a board.

### Controller Port Ownership (`components/driver/port.h`)

A single owner opens a controller before publishing handles. `sf_driver_port_t` holds its controller number and `sf_mutex_t`. The port lock serializes I/O after publication and [holds the clocks](power.md#hold-the-clocks) until the unlock. Hardware that keeps running afterwards needs its own hold. A driver whose timing depends on HCLK also [follows its changes](clock.md#follow-a-change-in-your-own-driver). The owner stops all clients before closing the controller. Serialize lifecycle changes in application code. Reopening a controller can reuse the same handle storage.

---

## DMA channels (`//components/dma`)

The HCPU uses DMAC1 on SF32LB52 and GPDMA1 on SF32LB57. Both expose channels `dma1_ch1` through `dma1_ch8`. The product reserves channels for the image. At runtime, the driver leases an available channel from that pool and routes the requested peripheral to it.

### Reserve a pool

Under the image's `components` in `product.yaml`, reserve one channel per simultaneously held lease. A full-duplex SPI bus uses two leases.

```yaml
components:
  dma:
    ch1: {channel: dma1_ch1}
    ch5: {channel: dma1_ch5}
```

Pass `bindings = {"dma": dma_bindings}` to `firmware_image()` as in the [Nano BUILD file](../examples/nano_dma/BUILD.bazel). This emits `const uint32_t app_dma_channels` (bit 0 grants channel 1) and a `DMAC1_CH<N>_IRQHandler` wrapper for each granted channel. Call `sf_dma_init(app_dma_channels)` once before any DMA client opens.

### Use a lease

Include [`components/dma/dma.h`](../components/dma/dma.h). Call `sf_dma_acquire(request, &ch)` to obtain an `sf_dma_channel_t`. Only one owner can hold a particular peripheral request. Multiple owners can lease `SF_DMA_MEMORY` concurrently. The pool returns `SF_ERR_BUSY` if the request is in use or no channel is available.

| Source | Receive | Transmit |
| --- | --- | --- |
| SPI1 | `SF_DMA_SPI1_RX` | `SF_DMA_SPI1_TX` |
| SPI2 | `SF_DMA_SPI2_RX` | `SF_DMA_SPI2_TX` |
| USART1 | `SF_DMA_UART1_RX` | `SF_DMA_UART1_TX` |
| USART2 | `SF_DMA_UART2_RX` | `SF_DMA_UART2_TX` |
| USART3 | `SF_DMA_UART3_RX` | `SF_DMA_UART3_TX` |
| [PTM1](ptm.md#fifos-and-dma) core `n`, SF32LB57 | `SF_DMA_PTM1_RX0 + n` | `SF_DMA_PTM1_TX0 + n` |
| [Audio processor](audio.md#audio-processor-and-codec-drivers), capture channel `n` of 2 and playback channel `n` of 4 | `SF_DMA_AUDPRC_RX0 + n` | `SF_DMA_AUDPRC_TX0 + n` |

`sf_dma_acquire` returns `SF_ERR_NOT_SUPPORTED` for a request that the chip does not have. The FIFOs of PTM1 and of the audio processor hold 32-bit words, so their buffers and sizes are multiples of four bytes.

The peripheral driver controls its DMA request-enable bits and starts RX before TX for duplex transfers. Keep each lease under a single owner's control. Different leases can operate in parallel.

- **Synchronous transfers** use `sf_dma_start_rx`, `sf_dma_start_tx` or `sf_dma_start_copy`, followed by [`sf_dma_wait(ch)`](#synchronous-waits). For a blocking copy between disjoint buffers, `sf_dma_copy(dst, src, size)` manages the lease internally.
- **One-shot interrupts** use `sf_dma_copy_async(ch, dst, src, size, cb, user)`, `sf_dma_rx_async(ch, dst, size, false, cb, user)` or `sf_dma_tx_async(ch, src, size, false, cb, user)`. Wait for the callback or cancel. Calling `sf_dma_wait` on an interrupt transfer returns `SF_ERR_INVALID_STATE`.
- **Circular transfers** use `true` in the RX or TX call. Process the completed half before DMA returns to it. If half and full events accumulate, the manager stops the transfer and reports `SF_DMA_ERROR`.
- **Progress** is available from `sf_dma_remaining(ch)` in any context. It returns the bytes left of a running transfer or of the current pass through a ring, and zero for an idle lease.
- **Cleanup** uses `sf_dma_cancel(ch)` to stop a transfer silently and `sf_dma_release(ch)` to return an idle lease. Copies of the released handle become invalid.

Keep buffers alive until completion or cancellation. Transfers span 1 through `SF_DMA_MAX_SIZE` (65,535) bytes. Before arming a channel, the driver checks each buffer against the image's [DMA access grants](runtime-and-memory.md#dma-access-validation-componentsmemoryregionsh). On SF32LB57-LCD the grants let `const` data in NOR serve as a source. Before code [programs or erases NOR](storage.md#while-the-nor-is-busy), it must stop every transfer that reads from it, including synchronous copies running in other tasks. While the application runs from the [`ota` slot](storage.md#updates), the same applies before a read through the flash, settings, file or update API. The DMA driver does not enforce this rule.

The [Nano example](../examples/nano_dma/) runs two SRAM copies without external wiring, polling channel 1 and checking the channel 5 interrupt. A zero `sf_exit_status` indicates success. The [SF32LB57-LCD example](../examples/sf32lb57_lcd_dma/) also checks pool exhaustion and unaligned transfers.

---

## I²C Master (`//components/i2c_master`, `//components/i2c`)

The SF32LB52 and SF32LB57 HCPU each provide four independent controllers. Use `&sf_i2c1`, `&sf_i2c2`, `&sf_i2c3` or `&sf_i2c4` with the [master API](../components/i2c_master/i2c_master.h). Each controller has its own static bus storage and lock.

### Open a bus

Route SCL and SDA **before** opening the controller. For custom wiring, link [Pinmux](pinmux.md) and `//components/i2c_master`. Select the matching signals in C, enable both inputs and choose pulls suitable for the circuit. For example, after routing `SF_I2C1_SCL` and `SF_I2C1_SDA`, the owner opens I²C1 with the following code.

```c
#include "components/i2c_master/i2c_master.h"

sf_err_t open_bus(sf_i2c_bus_handle_t *bus)
{
    const sf_i2c_bus_config_t config = {.clock_hz = 100000};
    return sf_i2c_open(&sf_i2c1, &config, bus);
}
```

The bus default must be `100000` or `400000` Hz. Opening a busy controller or one with either line held low returns `SF_ERR_BUSY`. For the standard expansion wiring, the BSP helpers handle both routing and opening at 100 kHz.

| BSP library | Call | I²C1 SCL | I²C1 SDA |
| --- | --- | --- | --- |
| [`//components/boards/nano:i2c`](../components/boards/nano/i2c.h) | `sf_nano_i2c_open(&bus)` | PA41 | PA42 |
| [`//components/boards/sf32lb57-lcd:i2c`](../components/boards/sf32lb57-lcd/i2c.h) | `sf32lb57_lcd_i2c_open(&bus)` | PA22 | PA23 |

### Address a device and transfer data

An `sf_i2c_device_t` is a caller-owned value. Its `bus` borrows an open `sf_i2c_bus_handle_t`. Use an unshifted 7-bit address from `0x08` through `0x77`. An omitted or zero `clock_hz` inherits the bus default. A device can request `100000` or `400000` Hz for its own transfers. The driver selects the rate while holding the bus lock.

```c
const sf_i2c_device_t sensor = {.bus = bus, .address = 0x44};
const sf_i2c_device_t second = {.bus = bus, .address = 0x45, .clock_hz = 400000};
```

Creating or copying a device value performs no I/O and reserves no address. The application coordinates devices at the same address and checks for hardware through the device's protocol.

| Operation | Call |
| --- | --- |
| Write | `sf_i2c_write(&sensor, data, size, wait_ms)` |
| Read | `sf_i2c_read(&sensor, data, size, wait_ms)` |
| Write and read under one lock with repeated START | `sf_i2c_write_read(&sensor, tx, tx_size, rx, rx_size, wait_ms)` |
| Access one 8-bit register on a register-based device | `sf_i2c_read_reg8(&device, reg, &value, wait_ms)` or `sf_i2c_write_reg8(&device, reg, value, wait_ms)` |

Call the synchronous operations above from task context. The `wait_ms` argument bounds mutex contention. The [bus time](#synchronous-waits) has a separate finite limit. A stalled bus returns `SF_ERR_TIMEOUT` after the driver aborts the transaction. Stop all clients before `sf_i2c_close(bus)` and discard all borrowed values. The caller owns the pads throughout. To reuse them, save their settings before routing and restore them after closing the bus.

### Interrupt-driven I²C

Use `sf_i2c_write_async`, `sf_i2c_read_async` or `sf_i2c_write_read_async` from task context. Each function takes the same device and buffers as its synchronous counterpart, followed by `done` and `user` in place of `wait_ms`. A combined transfer keeps the controller through a repeated START and the final STOP. The driver copies the address and rate during submission. Each controller supports one outstanding transaction and needs no DMA channel.

```c
#include "components/i2c_master/i2c_master.h"
#include <stdatomic.h>
#include <stdbool.h>

struct sample_request {
    uint8_t reg;
    uint8_t bytes[2];
    sf_err_t result;
    atomic_bool ready;
};

static void finished(void *user, sf_err_t result)
{
    struct sample_request *request = user;
    request->result = result;
    atomic_store(&request->ready, true);
}

sf_err_t read_pair(const sf_i2c_device_t *device, struct sample_request *request, uint8_t reg)
{
    request->reg = reg;
    atomic_store(&request->ready, false);
    return sf_i2c_write_read_async(device, &request->reg, 1, request->bytes, 2, finished, request);
}
```

Initialize the request before submission. An error return leaves ownership with the caller and produces no callback. After `SF_OK`, keep the request alive and leave the buffers untouched until completion or successful cancellation. Check `atomic_load(&request->ready)` before using `result`. Only consume the received bytes on `SF_OK`. A failure can leave a partial read.

The controller invokes `done(user, result)` once in its IRQ at priority 5, possibly before submission returns. A successful transfer reports `SF_OK` after STOP. A rejected address or data byte reports `SF_ERR_NACK`. Arbitration loss and other controller faults report `SF_ERR_IO`. Keep the callback short and nonblocking. Linking the asynchronous operations, or any transfer in an RTOS image, reserves all four I²C vectors. Each active controller enables only its own IRQ.

Submissions and `sf_i2c_cancel(bus)` try the mutex once. A pending transaction makes synchronous operations, other submissions and close return `SF_ERR_BUSY` on that bus regardless of `wait_ms`. Other buses remain available. The application sets a deadline for a stalled device. Coordinate cancellation with every client sharing the bus, since it targets the **current bus transaction**. Completion may win the race before cancellation. A successful cancel suppresses any remaining callback and releases the buffers, including when the controller is already idle. A busy mutex returns `SF_ERR_BUSY` and leaves the transaction alone. After an abort, a new transfer can report `SF_ERR_BUSY` until the lines return to idle.

### SHT30 temperature and humidity (`//components/sht30`)

The [SHT30 driver](../components/sht30/sht30.h) takes a device value by reference. Call `sht30_measure(&sensor, &sample)` with an idle SHT30-DIS and a caller-owned `sht30_sample_t`. Serialize measurements on each sensor. A command starts a conversion, the task sleeps for 20 ms with the bus available to other clients, then a read retrieves both words and their CRCs.

The [Nano interrupt example](../examples/nano_i2c_async/main.c) uses the same wiring and sensor. Build it with `sdk.py build nano_i2c_async`. It sends the two-byte command with `sf_i2c_write_async`, waits for conversion, reads six bytes with `sf_i2c_read_async` and calls `sht30_decode(frame, &sample)` in task context. The decoder needs a complete six-byte frame in wire order and changes the sample only when both CRCs pass. The IRQ publishes the result with release ordering. The task checks the result with acquire ordering and requests cancellation after 50 one-millisecond waits. The example has exclusive use of the bus so cancellation cannot affect another client.

On success, `sample.temperature_mc` is in thousandths of a degree Celsius and `sample.humidity_milli_pct` is in thousandths of a percent relative humidity. An error leaves the sample unchanged. A failed CRC returns `SF_ERR_IO`. A missing sensor can return `SF_ERR_NACK`. See the [Nano](hardware-and-silicon.md#nano-sht30) and [SF32LB57-LCD](hardware-and-silicon.md#attach-an-sht30-to-the-same-bus) wiring examples.

### SF32LB57-LCD bus ownership

The onboard AW9523 occupies address `0x59` even when its driver is absent. To share I²C1 with the sensor, link `//components/boards/sf32lb57-lcd:rgb` and call `sf32lb57_lcd_rgb_open(bus, &rgb)`. Close RGB successfully before closing the bus. The [shared bus test](../tests/sf32lb57_lcd_shared_bus_test.c) exercises both clients with a simulated controller. The `:blink_runner` adapter already owns I²C1 and the expander. Choose the serial-only `:runner` when the application needs to own the bus.

---

## SPI Master (`//components/spi_master`, `//components/spi_device`, `//components/spi`)

The SF32LB52 and SF32LB57 HCPU each provide two independent SPI controllers. Pass `&sf_spi1` or `&sf_spi2` to the [master API](../components/spi_master/spi_master.h). Each has its own bus lock, IRQ and pair of DMA requests. Transfers are full-duplex, 8-bit and MSB first.

### Open a bus and select a device

For internal loopback, leave `cs` zeroed and skip external wiring. This example exchanges two bytes on SPI1 using polling.

```c
#include "components/spi_master/spi_master.h"

sf_err_t loopback(uint8_t rx[2])
{
    const sf_spi_bus_config_t config = {.loopback = true};
    sf_spi_bus_handle_t bus;
    sf_err_t result = sf_spi_open(&sf_spi1, &config, &bus);
    if (result != SF_OK) {
        return result;
    }
    const sf_spi_device_t device = {.bus = bus, .mode = 0, .clock_hz = 1000000};
    const uint8_t tx[2] = {0x12, 0x34};
    result = sf_spi_transfer(&device, tx, rx, sizeof(tx), 50);
    sf_err_t closed = sf_spi_close(bus);
    return closed == SF_OK ? result : closed;
}
```

Each `sf_spi_device_t` borrows the open bus. Creating or copying one reserves no resources. The driver applies the device's mode (0–3) and clock for each transfer. Specify a maximum `clock_hz` from 377,953 to 24,000,000 Hz. A divider of 2–127 keeps the actual 48 MHz source divided down to the requested rate or less. Each transfer adds at least 16 serial clocks before the chip select and after its release, while the controller starts and stops.

External devices use `.loopback = false`. The application or BSP routes the signals and supplies a distinct [chip select](../components/spi/cs.h) per physical device. Drive each select inactive before connecting the clock. The driver calls `cs.set(cs.context, true)` to select the device and `cs.set(cs.context, false)` to release it. This callback must be bounded, infallible and safe with interrupts masked. Never call SPI APIs from it.

### Transfers and buffer lifetime

| Operation | Call |
| --- | --- |
| Synchronous polling or [DMA](#synchronous-waits) | `sf_spi_transfer(&device, tx, rx, size, wait_ms)` |
| One-shot DMA | `sf_spi_transfer_async(&device, tx, rx, size, callback, user)` |
| Circular DMA | `sf_spi_start_circular(&device, tx, rx, size, callback, user)` |
| Cancel an active transfer from task context | `sf_spi_stop(&device)` |

One CS assertion covers the whole transfer or stream. In polling mode, `tx == rx` is valid. A null TX sends `0xff` and a null RX discards input. The `wait_ms` argument bounds contention on the bus lock. An active asynchronous operation reserves its bus and competing transfers return `SF_ERR_BUSY`.

For DMA, initialize the [DMA channel pool](#dma-channels-componentsdma) before opening the bus with `.dma = true`. The bus holds one RX and one TX lease until close. Supply two disjoint DMA-accessible buffers. One-shot completion waits for both channels and the final clock edge. A circular stream needs an even byte count and reports `SF_DMA_HALF` and `SF_DMA_FULL` on RX boundaries. DMA faults and SPI overrun, underrun or bus errors end the transfer with `SF_DMA_ERROR`.

Keep the device at a stable address, its fields and TX data unchanged, and both buffers and callback contexts alive until the terminal callback returns or cancellation succeeds. Pass the **same device object** to `sf_spi_stop`. Stopping is idempotent and silent, and can truncate the current frame. Quiesce all clients before `sf_spi_close(bus)`, then discard borrowed device values.

### Optional product settings

```yaml
components:
  spi_master:
    external: {controller: spi1, loopback: false, dma: false}
  spi_device:
    sensor: {mode: 0, clock_hz: 4000000}
```

A `spi_master` instance claims `spi1` or `spi2`. Register [the two binding functions](../components/spi_master/bindings.bzl) under `spi_master` and `spi_device` in the image's `bindings` map. The example generates these constants for the application to declare.

```c
extern const sf_spi_controller_t *const app_spi_external_controller;
extern const sf_spi_bus_config_t app_spi_external_bus;
extern const sf_spi_device_t app_spi_sensor_device;
```

Pass `app_spi_external_controller` and `&app_spi_external_bus` to `sf_spi_open`. Copy `app_spi_sensor_device` into a local device, set its `bus`, and supply `cs` for external transfers. The [SF32LB52 probe](../tests/spi52/main.c) uses both controllers with independent settings.

### External SPI on SF32LB57-LCD

The [SF32LB57-LCD SPI example](../examples/sf32lb57_lcd_spi/main.c) defaults to internal loopback. For wired loopback, check that PA24, PA25, PA28 and PA29 are free, including any camera connection. Connect PA24 to PA25 and set `loopback: false` in the [product](../examples/sf32lb57_lcd_spi/product.yaml).

For an external SPI1 device, link [`//components/boards/sf32lb57-lcd:spi`](../components/boards/sf32lb57-lcd/spi.h). Check each result and unwind any completed steps on setup failure.

1. Open SPI1. Zero-initialize an `sf32lb57_lcd_spi_pins_t pins` and one `sf32lb57_lcd_spi_cs_t cs` per device. Keep them at stable addresses.
2. Call `sf32lb57_lcd_spi_cs_open(&cs, SF_PA29, &device.cs)` to drive the active-low select inactive. PA30 is also available. Prepare every select before proceeding.
3. Call `sf32lb57_lcd_spi_pins_open(&pins)`. This routes MISO to PA25, MOSI to PA24 and finally SCLK to PA28.
4. After transfers stop, close the bus, then call `sf32lb57_lcd_spi_pins_close(&pins)` before `sf32lb57_lcd_spi_cs_close(&cs)` to restore the saved pads.

See [SF32LB57-LCD asynchronous DMA](../examples/sf32lb57_lcd_async/main.c) for circular streaming, error recovery, and returning both channels to the pool.

---

## UART Driver (`//components/uart_driver`, `//components/uart`)

The SF32LB52 and SF32LB57 HCPU drivers expose `sf_uart1`, `sf_uart2` and `sf_uart3`. Each controller has its own lock and transfer state. Route TX and RX with [pinmux](pinmux.md) before opening a custom port. The board or application owns the pad settings throughout.

```c
#include "components/uart_driver/uart_driver.h"

sf_err_t send_message(void)
{
    const sf_uart_config_t config = {.baud_rate = 115200};
    sf_uart_handle_t uart;
    sf_err_t result = sf_uart_open(&sf_uart2, &config, &uart);
    if (result != SF_OK) {
        return result;
    }
    result = sf_uart_write_string(uart, "ready\n", 50);
    sf_err_t closed = sf_uart_close(uart);
    return result == SF_OK ? closed : result;
}
```

The default configuration sets up asynchronous 8N1 with a 48 MHz peripheral clock. The driver accepts baud rates whose integer divider fits 16 through 65535, using 8× oversampling above 3 Mbaud and 16× otherwise. The actual baud rate depends on the integer divider. Close restores the saved USART configuration and turns off the clock of USART2 and USART3.

Set `.inherit = true` to validate the existing format and divider without reprogramming the controller. SF32LB57-LCD uses this mode for the ROM console on USART1 at 1 Mbaud. It returns `SF_ERR_BUSY` if a DMA request or an interrupt of the controller is enabled. Close leaves an inherited controller as it is. The SF32LB57-LCD handshake discards bytes flagged with a receive error.

| SF32LB57-LCD dependency | Handle ownership |
| --- | --- |
| [`//components/boards/sf32lb57-lcd:console`](../components/boards/sf32lb57-lcd/console.h) | Call `sf32lb57_lcd_console_open(&uart)` to take ownership. Call `sf_uart_close(uart)` after all users stop. |
| [`//components/boards/sf32lb57-lcd:runner` or `:blink_runner`](../components/boards/sf32lb57-lcd/runner.h) | Borrow `sf32lb57_lcd_runner_console()` in the application. The runner owns the handle through the final status line. Leave it open and finish outstanding DMA before returning. |

### Polling API (`components/uart_driver/uart_driver.h`)

```c
sf_err_t sf_uart_open(const sf_uart_controller_t *controller, const sf_uart_config_t *config,
                      sf_uart_handle_t *out);
sf_err_t sf_uart_close(sf_uart_handle_t uart);
sf_err_t sf_uart_write(sf_uart_handle_t uart, const void *data, size_t length, uint32_t wait_ms);
sf_err_t sf_uart_write_string(sf_uart_handle_t uart, const char *text, uint32_t wait_ms);
sf_err_t sf_uart_read(sf_uart_handle_t uart, void *data, size_t capacity, size_t *received, uint32_t wait_ms);
```

`wait_ms` limits lock contention. Polling writes wait for the final stop bit. `sf_uart_read()` drains available bytes and returns immediately when the FIFO is empty. On a line error, it returns `SF_ERR_IO` and reports the valid prefix in `*received`.

### DMA & Async API (`components/uart_driver/uart_dma.h`)

```c
sf_err_t sf_uart_write_dma(sf_uart_handle_t uart, const void *data, size_t size, uint32_t wait_ms);
sf_err_t sf_uart_write_async(sf_uart_handle_t uart, const void *data, size_t size, sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_read_async(sf_uart_handle_t uart, void *data, size_t size, sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_start_tx_circular(sf_uart_handle_t uart, const void *data, size_t size, sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_start_rx_circular(sf_uart_handle_t uart, void *data, size_t size, sf_dma_callback_t cb, void *user);
sf_err_t sf_uart_stop_tx(sf_uart_handle_t uart);
sf_err_t sf_uart_stop_rx(sf_uart_handle_t uart);
```

Link `//components/uart_driver:dma` and initialize the DMA pool with the image's granted channels. Each active direction needs a separate lease and DMA-accessible buffer. Keep the buffers valid through completion or a successful stop.

- Each UART can run one async TX and one async RX stream concurrently. Circular transfers alternate half and full callbacks on two equal buffer halves. Stopping one direction leaves the other active.
- `sf_uart_write_async()` waits for the USART Transmission Complete (`TC`) interrupt after DMA completion so `SF_DMA_DONE` guarantees the final stop bit has left the wire.
- Linking async UART operations installs `USART1_IRQHandler`, `USART2_IRQHandler` and `USART3_IRQHandler`. Reserve all three vectors for this driver. Only a UART with an active transfer enables its interrupt. Polling and synchronous DMA alone leave the vectors available.
- RX parity, framing, noise and overrun faults end the affected RX transfer with `SF_DMA_ERROR`. Callbacks run in interrupt context and must avoid blocking operations.

See [`examples/sf32lb57_lcd_async/`](../examples/sf32lb57_lcd_async/) for concurrent SPI1 + USART1 async and circular DMA usage.

---

## Logical Output, GPIO, AW9523 & Pulse

### Logical Output Contract (`//components/output`)

[`components/output/output.h`](../components/output/output.h) defines three functions for applications that use logical output numbers. Link an implementation explicitly.

```c
bool sf_output_open(uint32_t pin);
bool sf_output_write(uint32_t pin, bool high);
bool sf_output_latch(uint32_t pin, bool *high);
```

The [Lab runner](../components/boards/lab/runner.c) implements virtual channels 0–2. [Nano output](../components/boards/nano/output.c) maps channels 0 and 1 to PA41 and PA42. The [SF32LB57-LCD blink runner](../components/boards/sf32lb57-lcd/blink_runner.c) maps 1, 2 and 3 to red, green and blue. Open each output once before writing or verifying it. The SF32LB57-LCD adapter counts successful latch checks in `sf_verified_edges`.

### GPIO lines and edge interrupts

The [GPIO API](../components/gpio/gpio.h) takes a line by value. GPIO1 supports PA line indices 0–44 on SF32LB52 and 0–57 on SF32LB57. The available pads depend on the exact package. Use [Pinmux](pinmux.md) separately in the BSP or application.

```c
const sf_gpio_line_t led = {&sf_gpio1, 41};
sf_err_t err = sf_gpio_configure(led, SF_GPIO_OUTPUT_LOW);
```

Configure the initial output low or high before routing the pad, as in the [part-only example](../examples/direct/main.c). After successful setup, `sf_gpio_write(led, true)` sets one bit atomically. Use `sf_gpio_latch(led, &high)` to read the commanded level and `sf_gpio_read(led, &high)` to sample a pad with its input buffer enabled. `SF_GPIO_INPUT` disables the output driver.

Use `sf_gpio_watch(line, SF_GPIO_BOTH, on_edge, user)` to switch a line to input and register a callback. Select `SF_GPIO_RISING` or `SF_GPIO_FALLING` for one edge. The optional interrupt code owns the GPIO1 vector and dispatches enabled, pending lines in both banks. The callback runs at interrupt priority 5. Keep it short and nonblocking. Events on the same line may coalesce. Call `sf_gpio_unwatch(line)` in task context before releasing the callback context or reconfiguring the line. Serialize configuration changes for a given line. The GPIO driver leaves wake-source configuration and AON or PMUC flags to [light sleep](power.md) or the application. On SF32LB52 a line with its extended interrupt enabled returns `SF_ERR_BUSY`.

A project can use the [`gpio_out` contract](../components/gpio_out/component.yaml) to claim a declared pin alias during configuration. The claim reserves the alias's resource ID. A logical output number such as Nano `probe` is meaningful to its output implementation and cannot be used as a physical GPIO number.

### AW9523 I²C I/O Expander (`//components/aw9523`)

The AW9523 driver controls GPIO outputs on either port. Initialize a separate client for each port, for example `sf_aw9523_t chip = {.device = {.bus = bus, .address = 0x59}};` on SF32LB57-LCD. Serialize compound operations on a port and keep the bus open through restoration. The driver preserves unclaimed bits and the global control register. Port 0 requires a pull-up for a high level in open-drain mode.

- `sf_aw9523_probe(&chip, SF_AW9523_PORT1)` checks the chip ID and saves the selected port’s latch, GPIO mode and direction. Use `SF_AW9523_PORT0` for Port 0.
- `sf_aw9523_open` sets the latch before enabling one GPIO output. `sf_aw9523_write` verifies the updated latch. `sf_aw9523_read` also checks the physical input against the latch.
- `sf_aw9523_restore(&chip)` restores only the claimed pins, including a partial open. Retry after a failed restore before releasing the bus or changing ports.

### TCA9555 I²C I/O Expander (`//components/tca9555`)

The [TCA9555 driver](../components/tca9555/tca9555.h) has no state. Pass a device with an open bus and an address from `0x20` to `0x27`. Bits 0–7 of a mask are P00–P07 and bits 8–15 are P10–P17.

- `sf_tca9555_drive(&chip, mask, levels)` sets the latches of the selected lines before their direction and reads both back.
- `sf_tca9555_read(&chip, &levels)` returns the levels of all 16 lines. `sf_tca9555_release(&chip, mask)` turns lines into inputs.
- The chip has no ID register. Serialize the calls for one chip, because each one combines several transfers. The [Mosaico expander](hardware-and-silicon.md#mosaico--sf32lb57-core-board) adds a lock.

### SF32LB57-LCD RGB LED

The [SF32LB57-LCD RGB API](../components/boards/sf32lb57-lcd/rgb.h) keeps the expander state private behind an `sf32lb57_lcd_rgb_handle_t`. A successful open probes the chip. The first write to a color configures that output. `sf32lb57_lcd_rgb_write(rgb, SF32LB57_LCD_GREEN, true)` lights the active-low green LED. `sf32lb57_lcd_rgb_read(rgb, SF32LB57_LCD_GREEN, &on)` checks that the physical input agrees with the output latch. One mutex protects each complete read-modify-verify sequence.

On a failed pin setup, stop the users and call `sf32lb57_lcd_rgb_close(rgb)` to restore the original register values. A failed close retains the handle for a retry. The caller continues to own the bus.

### Pulse Generator (`//components/pulse`)

Configurable timed digital output train built over `components/output` and `components/runtime:time`:

- `component.yaml` supports `enabled`, `pin`, `period_ms`, `duty_percent`, `cycles`, `trace`, and `rising_only` (`x-visible-if: cfg.trace`), derives `high_ms` and `low_ms`, activates Bazel feature `pulse.trace`, and claims `pin`.
- `sf_pulse_run()` / `sf_pulse_emit()` emit pulse trains, verify output latches, and optionally trace `P<pin>=<0|1>\n` transitions via `components/pulse/trace.c`.

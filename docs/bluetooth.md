# Bluetooth LE

SiFli SDK Next supports dual-core Bluetooth LE on **SF32LB57x** (`sf32lb57-lcd`) by compiling and embedding an independent LCPU ROM controller extension inside an HCPU NOR XIP application and exposing both a freestanding H4 beacon/scanner and a full **Zephyr BLE Host** (GAP/GATT/ATT/L2CAP) on FreeRTOS.

---

## Host source selection

One [SiFli-Bluetooth selection](build-and-configuration.md#third-party-sources) supplies the freestanding H4 client's wire definitions and the GATT application's Zephyr host. The [SF32LB57-LCD GATT project](../examples/sf32lb57_lcd_gatt/deps.MODULE.bazel) shows how to select a checkout. For an unmodified checkout compatible with the SDK release, apply [`hci.patch`](../components/bluetooth/hci.patch) first and [`host.patch`](../components/ble_host/host.patch) second. A fork with these changes already applied can omit the patches.

The SDK builds the LCPU controller from [`components/ble_controller`](../components/ble_controller/), including its own [ROM patch](../components/ble_controller/patch_data.c). Changing the host source leaves that image in place. Keep the host compatible with the controller's HCI transport.

---

## Dual-Core Architecture

```mermaid
flowchart LR
    subgraph HCPU ["HCPU (Cortex-M33, aapcs_vfp, FreeRTOS)"]
        App["Application<br/>(GATT Service or Beacon)"]
        Host["ble_host (Zephyr Host)<br/>or bluetooth (Beacon)"]
        Ctrl["ble_controller (HCPU host side)<br/>RF Calibration + LCPU Boot + IPC"]
    end
    subgraph IPC ["Shared SRAM + Mailboxes"]
        TX["TX Ring 0x2007FE00<br/>MAILBOX1.C1ITR"]
        RX["RX Ring 0x20413A00<br/>MAILBOX2.C1ICR"]
    end
    subgraph LCPU ["LCPU (Cortex-M33, aapcs_soft, 24 MHz)"]
        ROM["Bluetooth Controller ROM"]
        Patch["Embedded ble_controller<br/>(.vendor_patch + boot handshake)"]
    end

    App --> Host --> Ctrl
    Ctrl --> TX --> ROM
    ROM --> RX --> Ctrl
    ROM <--> Patch
```

### SoC ROM Service Declaration

The [SF32LB57x platform](../components/soc/sf32lb57x/platform.yaml) declares the following `rom_services.bluetooth` contract.

- Allocates the LCPU code window (`lp_extra + 0xa000`, `0x3600` bytes at `0x20410000`).
- Reserves LCPU ROM heap, exchange memory, config, and IPC rings so application images cannot collide with radio memory.
- Claims radio peripherals (`BT_MAC`, `BT_PHY`, `BT_RFC`, `PATCH`, `MAILBOX1.CH0`, `MAILBOX2.CH0`) and `dma2.ch8`.
- Borrows `GPADC` during startup. The HCPU samples the RF loop with it before the LCPU starts. An application that also measures with GPADC lists `gpadc1` under [`peripherals`](build-and-configuration.md#controllers-opened-in-c) and opens it after `sf57_controller_start()` succeeds. Calibration and [GPADC conversions](analog.md#ownership-and-errors) exclude each other. The start fails with `RF calibration` when a conversion is running, and a conversion during calibration returns `SF_ERR_BUSY`. A failed start can leave the converter enabled, and `sf_gpadc_open()` then returns `SF_ERR_BUSY`. GPADC measurements while Bluetooth runs are not qualified on hardware.
- Grants the `ble_hci` capability to the HCPU host image, enabling `bluetooth` or `ble_host` component checks to pass.

---

## LCPU Controller Extension (`//components/ble_controller`)

### Build-Time Embedding

The SF32LB57-LCD Bluetooth examples require [XIP mode](build-and-configuration.md#select-the-boot-mode). The host boots from NOR and carries the LCPU ROM extension. The resolver rejects `--mode sram` for this topology. Declare the LCPU image in `product.yaml` with `embedded_in: app` and `rom: bluetooth`.

```yaml
images:
  lcpu:
    core: lcpu
    runtime: baremetal
    embedded_in: app
    rom: bluetooth
    components:
      ble_controller: {}
```

In `BUILD.bazel`, call `embed_controller(name = "radio_boot", plan = PLAN)` from `//components/ble_controller:defs.bzl`. It compiles `:lcpu` under the `lcpu`/`aapcs_soft` platform with `patch.ld.tpl` (enforcing zero writable RAM globals, `0x48434150` header, entry at `0x20411001`, and zeroed vendor patch workspace), packs the binary into `controller_bytes.inc`, and exposes `sf_ble_controller_boot()` to the HCPU application. The call prints the boot report that `sdk.py run` checks. `sf_ble_log_word()` prints further values in the same format.

[The NOR manifest generator](../components/nor/manifest.py) verifies the exact `lcpu.bin` payload is embedded once inside `app.bin` and records its offset, load address, and SHA-256 under `flash.json["embedded"]`.

### Boot, Calibration & IPC Transport

`sf57_controller_start()` (called via `sf_ble_controller_boot()`):
1. Verifies HCPU silicon IDs (`CPUID 0x410FD214`, `IDR 0xC2051C01`) and controller image header.
2. Holds LCPU in `CPUWAIT`, configures the 24 MHz LCPU clock, initializes the ROM configuration block (`0x20413800`) and HCPU→LCPU TX ring (`0x2007FE00`), copies the patch image to `0x20410000`, and programs hardware `PATCH` breakpoints.
3. Executes full RF calibration (`sf57_rf_calibrate()`, using a bounded 6 KiB bump allocator, EFUSE bank 1 trim, and 4 s DWT deadline).
4. Releases LCPU `CPUWAIT`, verifies the shared-memory challenge/response (`CPUID 0x410FD215`, `SF57_BOOT_DONE`), and validates the LCPU→HCPU RX ring (`0x20413A00`).
5. Exposes the H4 HCI transport contract (`components/hci/hci.h`):
   - `bool sf_hci_write(const uint8_t *packet, size_t size)` (publishes to TX ring and signals `MAILBOX1.C1ITR`)
   - `int sf_hci_read(uint8_t *out, size_t capacity)` (clears `MAILBOX2.C1ICR` and drains RX ring)
   - `void sf_hci_set_rx_callback(sf_hci_rx_cb_t callback, void *context)` (reports new RX data from the `LCPU2HCPU` interrupt at NVIC priority 5)
   - `void sf_hci_stop(void)` (resets the LCPU and the BLE MAC and holds the LCPU in `CPUWAIT` until a device reset)

Select HCLK before the controller starts. From then on [`sf_clock_set_hclk()`](clock.md#change-hclk) returns `SF_ERR_BUSY`, because boot delays, timeouts and RF calibration depend on a constant HCLK. An [MPU map](runtime-and-memory.md#memory-protection-unit--caches-componentsmpu) leaves the SRAM that holds the IPC rings uncached.

SF32LB57-LCD is tested with scanning, advertising and GATT connections at 48 MHz, and with GATT connections at 240 MHz. `sf_hci_stop()` and a controller start after a following `NVIC_SystemReset()` are not qualified on hardware.

---

## Option 1: Zephyr BLE Host & GATT Server (`//components/ble_host`)

`components/ble_host` integrates the **SiFli-Bluetooth Zephyr BLE Host** (peripheral role: GAP, GATT, ATT, L2CAP) running statically on **FreeRTOS** with zero dynamic heap allocation.

### Configuration (`product.yaml`)

```yaml
components:
  ble_host:
    peripheral:
      local_name: SiFli-57-GATT
      interval_ms: 100
      bonds: 0
```

- **Parameters**:
  - `local_name`: Advertised GAP name (`[A-Za-z0-9_.-]{1,26}`).
  - `interval_ms`: Advertising interval (`20..10240` ms, multiple of `5` ms; derives `interval_units = interval_ms * 8 / 5`).
  - `bonds`: Number of paired devices to remember (`0`, `1`, `2`, `4` or `8`). The default of `0` links no pairing, cryptography or storage code. See [Pairing and Bonds](#pairing-and-bonds).
- **Requirements**: `core == "hcpu"`, `"ble_hci" in capabilities`, `runtime == "freertos"`.
- **Linker Lists**: Automatically injects `rom_lists: [bt_conn_cb, bt_l2cap_fixed_chan, bt_gatt_service_static, settings_handler_static]` and `ram_lists: [net_buf_pool]` into the application linker script so `BT_GATT_SERVICE_DEFINE()` and `BT_CONN_CB_DEFINE()` work transparently.
- **Host Profile (`port/host_config.h`)**: Single peripheral connection (`CONFIG_BT_MAX_CONN=1`), 247-byte ATT/L2CAP TX MTU (`CONFIG_BT_L2CAP_TX_MTU=247`), dynamic device name, static `ble-host` workqueue task (1536 words, priority 2) and `ble-rx` task (768 words, priority 3).

### API (`components/ble_host/host.h`)

```c
typedef void (*sf_ble_host_fatal_cb_t)(int err);

typedef struct {
    bt_ready_cb_t ready;          /* Required. Runs on the Host work queue. */
    sf_ble_host_fatal_cb_t fatal; /* Optional. */
#ifdef CONFIG_BT_SMP              /* With a nonzero bonds value. */
    sf_nvs_handle_t bonds;        /* Required. Borrowed until a reset. */
#endif
} sf_ble_host_config_t;

int sf_ble_host_start(const sf_ble_host_config_t *config);
```

Starts the Host workqueue, waits for the controller's vendor-ready event (`0xFC11`) and enables the Host. All `ready`, connection, and GATT callbacks run on the Host workqueue. The `ble-rx` task sleeps until the controller interrupt reports data. If the controller does not start, the call returns an error with the radio off and runs no callback.

If the controller starts but Host initialization fails, for example because the controller rejects an HCI command, `ready` receives a negative Zephyr errno. With [bonds](#pairing-and-bonds), `ready` also receives errors from loading the store. Handle the error there: the controller keeps running, and `fatal` reports only the errors below. Another `sf_ble_host_start()` returns `-EALREADY` until the device resets.

### Fatal Errors

The Host stops for good when it can no longer trust the controller link. It halts the controller and its radio, prints `BLE HOST FAIL` and calls `fatal` once with a negative Zephyr errno.

| Error | Cause |
| --- | --- |
| `-EIO` | Corrupted RX ring |
| `-EPROTO` | Invalid H4 packet type or length, or a packet the Host rejects |
| `-ETIMEDOUT` | Incomplete packet for 500 ms, or a TX ring that stays full for 100 ms |
| `-ENOBUFS` | No free Host buffer for 500 ms |
| `-ENODEV` | HCI Hardware Error event |
| `-EFAULT` | Failed Host assertion, such as an HCI command without a reply for 10 s |

Connections end without a `disconnected` callback, and later Host calls fail or do not return. The callback runs in the `ble-rx` task. Save application state there and reset the device, for example with `NVIC_SystemReset()` from `components/cmsis/cm33.h`. Bluetooth restarts only from a reset. An assertion inside an interrupt or a locked section raises a [fault](runtime-and-memory.md#fault-records-componentsfault) instead.

### Pairing and Bonds

A nonzero `bonds` value adds LE Secure Connections pairing with bonds that survive a reset. The Host rejects legacy pairing and encryption keys shorter than 16 bytes. The controller computes the P-256 keys. A controller without P-256 reports `ready(-ENOENT)`. The [random number generator](peripherals.md#device-id-and-random-bytes) supplies nonces and passkeys.

1. Add `flash: {}` to the application's components and an NVS partition of at least 8 KiB to the product. The [GATT project](../examples/sf32lb57_lcd_gatt/ptab.overlay.yaml) places 16 KiB behind the application.
2. Open the partition with [`sf_nvs_open()`](storage.md#settings) and pass the handle in `config.bonds`. Without a handle, `sf_ble_host_start()` returns `-EINVAL`. Leave the store unchanged until `ready` runs.
3. Require encryption on the attributes with `BT_GATT_PERM_READ_ENCRYPT` and `BT_GATT_PERM_WRITE_ENCRYPT`.

By default, peers pair by Just Works, which encrypts the link without authenticating the peer. To authenticate it, register `bt_conn_auth_cb_register()` callbacks that show or enter a passkey and use the `_AUTHEN` permissions. `bt_conn_auth_info_cb_register()` reports the outcome of each pairing.

**Stored data**

- Bonds, subscriptions, the GAP name and the device identity use keys that start with `bt/`. The application can keep other keys in the same store. A bond with its subscriptions takes at most 240 of the store's 4080 bytes.
- **Keys are stored in plain text.** Anyone who can read the NOR can decrypt the traffic of bonded peers or impersonate the device.
- The device uses a random static address created on the first boot. Erasing the partition removes all bonds and changes the address.
- When all bonds are in use, new peers fail to pair until the application removes one with `bt_unpair()`. A peer that deleted its side of a Just Works bond also needs `bt_unpair()` before it can pair again.
- An image with a smaller `bonds` value loads only that many bonds and leaves the other records in the store. The remaining client features records can keep a bonded peer from storing its own. Erase the partition before you install such an image.
- The Host reports no error when a write to the store fails. Such a bond works until the next reset.

**Writes during a connection**

The Host stores a bond from the `ble-host` task when pairing completes, and subscriptions one second after the last change. The peer is usually connected at both times. `bt_unpair()` and `bt_set_name()` write from the calling task. Call them from a task, outside interrupts and locked sections.

Each write [disables interrupts while the NOR is busy](storage.md#while-the-nor-is-busy). A bond needs a few short program operations. When a sector of the store is full, the same write also erases a sector and moves the entries in use. The erase can take hundreds of milliseconds. Until it ends, no HCPU task runs and the peer gets no reply or notification. Data from the peer waits in the controller's 492-byte queue. The effect of a full queue is not known, and a damaged stream ends in a [fatal error](#fatal-errors). More sectors make erases less frequent but do not shorten them. Keep traffic low while a peer pairs or changes its subscriptions.

The Host does not stop DMA or display transfers before it writes, and it does not announce a write. In an image with `bonds`, keep the source of every DMA transfer and display layer out of NOR from `sf_ble_host_start()` on. Copy `const` tables and images to SRAM or PSRAM first.

Pairing with a real peer, P-256 in the SF32LB57 ROM and a sector erase during a connection are not qualified on hardware.

### GATT Peripheral Example (`examples/sf32lb57_lcd_gatt`)

[`examples/sf32lb57_lcd_gatt/`](../examples/sf32lb57_lcd_gatt/) implements a **Nordic UART Service (NUS)** echo server advertising as **`SiFli-57-GATT`**:

- **Service UUID**: `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`
- **RX Characteristic** (Write / Write Without Response): `6E400002-B5A3-F393-E0A9-E50E24DCCA9E`
- **TX Characteristic** (Read / Notify + CCCD): `6E400003-B5A3-F393-E0A9-E50E24DCCA9E`

Writing to RX echoes the payload back via TX notifications (when subscribed) and stores the last payload for TX reads. Upon disconnect, the `recycled` callback automatically resumes connectable advertising. A fatal Host error resets the device.

The [`bonds` preset](../examples/sf32lb57_lcd_gatt/configs/bonds.yaml) requires an encrypted link for both characteristics and the CCCD, and remembers four peers. The example never removes a bond. It refuses a fifth peer, and also a phone on which the user has chosen to forget the device. Resetting or flashing the board keeps the bonds. To start over, call `bt_unpair()` in the application or erase the 16 KiB `nvs` partition with `sftool -c SF32LB57 -p "$PORT" erase_region 0x12720000:0x4000`.

```sh
sdk.py build sf32lb57_lcd_gatt
sdk.py flash sf32lb57_lcd_gatt --port "$PORT"
sdk.py run sf32lb57_lcd_gatt --port "$PORT"
sdk.py build sf32lb57_lcd_gatt --preset bonds
```

---

## Option 2: Freestanding BLE Beacon & Scanner (`//components/bluetooth`)

For minimal footprint applications that talk directly over H4 HCI without the full Zephyr Host stack, `components/bluetooth` (`//components/bluetooth:beacon`) provides a lightweight advertiser and passive scanner.

### Configuration (`product.yaml`)

```yaml
components:
  bluetooth:
    beacon:
      local_name: SiFli-57-LL
      interval_ms: 200
      scan_ms: 750
```

- `interval_ms`: `100..10240` ms (multiple of `5` ms).
- `scan_ms`: `0..5000` ms passive scan window before starting non-connectable advertising (`BT_HCI_ADV_NONCONN_IND`).

### API (`components/bluetooth/beacon.h`)

```c
bool sf_ble_beacon_start(sf_ble_info_t *info, const sf_ble_config_t *config);
bool sf_ble_beacon_check(sf_ble_info_t *info);
```

`sf_ble_beacon_start()` waits for controller ready (`0xFC11`), resets HCI, queries local version/manufacturer metadata, generates a random static address via `LE_RAND`, runs the optional passive scan counting received advertising reports, and begins advertising. See [`examples/sf32lb57_lcd_ble/`](../examples/sf32lb57_lcd_ble/):

```sh
sdk.py build sf32lb57_lcd_ble
sdk.py flash sf32lb57_lcd_ble --port "$PORT"
sdk.py run sf32lb57_lcd_ble --port "$PORT"
```

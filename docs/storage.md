# Storage and Updates

SF32LB57 applications that execute from NOR can read and write the same device. [`flash`](../components/flash/flash.h) opens ptab partitions, [`nvs`](../components/nvs/nvs.h) keeps small settings, [`littlefs`](../components/littlefs/littlefs.h) stores files and [`ota`](../components/ota/ota.h) [replaces the application](#updates). The [SF32LB57-LCD example](../examples/sf32lb57_lcd_storage/main.c) counts its starts and installs a copy of itself as an update.

The command sequences follow the vendor HAL. They are tested on emulated NOR and [on SF32LB57-LCD and Mosaico](#check-updates-on-your-board). Before relying on stored data, measure the longest sector erase on your board and check that settings survive a power cut. Before shipping updates, work through the [hardware checklist](#check-updates-on-your-board).

## Set up a product

List `flash: {}` in the image's components. It generates the partition table that `nvs`, `littlefs` and `ota` need, and it requires `--mode xip`. Add the libraries to the application's `deps` and the partitions to the [project overlay](flash-and-boot.md#project-overlays).

```yaml
# product.yaml
components:
  startup: {}
  app_entry: {}
  flash: {}
```

```yaml
# ptab.overlay.yaml
partitions:
  - {op: add, name: nvs, type: data, subtype: nvs, region: mpi2, offset: 0xE22000, size: 16KB}
  - {op: add, name: files, type: data, subtype: littlefs, region: mpi2, offset: 0xE26000, size: 1896KB}
```

The boot NOR can have up to 16 MiB. The examples use `mpi2`. On a board that boots from MPI3, such as [Mosaico](hardware-and-silicon.md#mosaico--sf32lb57-core-board), write `region: mpi3`. A programming run with [`sdk.py flash`](flash-and-boot.md#programming-nor-flash-sdkpy-flash) leaves data partitions alone, except the [update records](#updates).

## Partitions

| Type and subtype | Access through `flash` |
| --- | --- |
| `data`, except `calibration` | Read, write and erase |
| `app` / `factory` and `app` / `ota` | The slot that is not running can be written. Without an `ota` slot the application is read only |
| All others | Read only |

Offsets are relative to the partition. Every range is checked before the NOR is touched, and every write and erase is read back. Programming only clears bits, so erase a sector of 4096 bytes before writing it again.

## While the NOR is busy

The CPU cannot fetch code from the NOR during a command. The driver runs each command from SRAM with maskable interrupts disabled, then invalidates the I-cache and D-cache lines of the changed range.

| Operation | One interval with interrupts disabled |
| --- | --- |
| Read | Up to 64 bytes |
| Write | One program operation of up to 64 bytes |
| Erase | One 4 KiB sector |

- A sector erase is the longest interval. Its duration depends on the NOR and its age and can reach hundreds of milliseconds. On one SF32LB57-LCD board and one Mosaico, each erase takes 12 to 20 ms, and programming 4 KiB takes 11 ms. Interrupts are served between sectors.
- The kernel tick and all drivers pause. Allow for the longest erase in UART and DMA timeouts.
- The [watchdog](peripherals.md#watchdog) keeps running. Its timeout has to cover the longest complete call, which can erase and program several times.
- The Bluetooth controller runs on the LCPU and does not use the NOR. Its 492-byte HCI queue can fill while the HCPU is paused. Erase while disconnected or with little traffic.
- **Code that programs or erases NOR first stops every transfer that reads from it.** This includes DMA channels, display layers and synchronous copies running in other tasks. The driver does not check this, because other drivers own those transfers. Each command also suspends the address alias, so an application that runs through the alias stops these transfers before a read as well.
- Keep the NMI disabled, because its handler is in the NOR. The SDK does not enable it.

If the NOR stops responding, the driver resets the chip. The code to return to cannot be read in that state.

## Settings

`sf_nvs_open("nvs", &store)` opens a partition of two or more sectors. An image has one store.

- After a successful `sf_nvs_set` or `sf_nvs_erase` the change is durable. A power failure during the call leaves either the previous or the new value.
- A key has up to 31 characters and a value up to 1024 bytes. The entries in use occupy at most 4080 bytes, whatever the size of the partition. Each one takes 8 bytes plus its key and value, rounded up to 4.
- Additional sectors extend the lifetime. The store appends changes to one sector and moves the entries in use to the next one when it is full. Only this move erases a sector.
- A move happens inside `sf_nvs_set` or `sf_nvs_erase`. It takes one sector erase, up to 65 program operations of up to 64 bytes each and a search for the entries in use. In emulation, a start that moves 330 keys executes 6.7 million instructions, and one that moves 20 keys 1.2 million. A sector that fails to erase or program adds another attempt on the next one. Include the move in the [watchdog timeout](#while-the-nor-is-busy).
- The store keeps a copy of the active sector in 4 KiB of static RAM. Each call reads the used part of the sector once.
- Values are stored in plain text.

`sf_nvs_next` visits all keys. Larger data belongs in a file.

## Files

`sf_littlefs_open("files", &config)` returns the configuration for the native `lfs_mount` and `lfs_format`. An image has one file system. All buffers are static and calls from different tasks are serialized. Open files with `lfs_file_opencfg` and supply a buffer of `SF_LITTLEFS_CACHE_SIZE` bytes for each. A blank partition does not mount until `lfs_format` has run.

Select another littlefs version in [`deps.MODULE.bazel`](../examples/sf32lb57_lcd_storage/deps.MODULE.bazel) as described for [third-party sources](build-and-configuration.md#third-party-sources).

## Updates

An update needs a second application slot and two sectors of records. The [example overlay](../examples/sf32lb57_lcd_storage/ptab.overlay.yaml) adds both.

```yaml
# ptab.overlay.yaml
partitions:
  - {op: add, name: main_b, type: app, subtype: ota, core: HCPU, region: mpi2, offset: 0x720000, size: 7MB}
  - {op: add, name: otadata, type: data, subtype: otadata, region: mpi2, offset: 0xE20000, size: 8KB}
```

The `ota` slot has the size of the factory slot and directly follows it. The same `app.bin` runs from either one, because BL2 maps the selected slot to the link address with the address alias of the MPI controller. Run a complete `sdk.py flash` when adding the slots, since the BL2 of a product without them always starts the factory slot.

### Install an update

1. Call `sf_ota_begin` with the length of the new `app.bin` and `sf_ota_write` for each received part.
2. Check where the image comes from. Call `sf_ota_finish` to select it, or `sf_ota_abort` to discard it. `sf_ota_finish` first checks the complete image in NOR. In emulation this executes about 20 million instructions per MiB in one call, so include it in the [watchdog timeout](#while-the-nor-is-busy).
3. Reset the board with `NVIC_SystemReset()`. This reset does not stop the SF32LB57 [watchdog](peripherals.md#watchdog). Close it first with `sf_wdt_close`, or choose a timeout that covers the image check and the start of the new image, which takes it over with `sf_wdt_open`.
4. BL2 starts the new image once. When its own checks pass, the application calls `sf_ota_confirm`.

Any reset before the confirmation returns to the previous image. This needs a reset, so an image that stops without one stays stopped. Select [`action: reset`](runtime-and-memory.md#fault-records-componentsfault), which covers faults and failures of the SDK's own startup, and start the [watchdog](peripherals.md#watchdog) early. A return from `sf_app_main()` still stops the image.

`sf_ota_info` reports the running slot and one of four states.

| State | Meaning |
| --- | --- |
| `SF_OTA_STABLE` | No update, or a confirmed one |
| `SF_OTA_PENDING` | The next reset starts the other slot |
| `SF_OTA_TRIAL` | This image is not confirmed. A new update is rejected, because the other slot is needed for the rollback |
| `SF_OTA_ROLLED_BACK` | BL2 returned to this slot, because the selected image was damaged or not confirmed |

### Contract

- **The installed BL2 stays in place.** An update keeps the partition table and the application's RAM layout. `sf_ota_finish` rejects an image with another link address or initial stack pointer. A BL2 without a separate NOR clock makes `sf_clock_set_hclk()` in the new image return `SF_ERR_INVALID_STATE`, so [handle its errors](clock.md#change-hclk).
- A power failure during any step leaves a bootable image. A partly written image is never started, and the record that selects an update takes effect only with its last write.
- `sf_ota_begin` withdraws an update that is still pending.
- If the selected image fails its [check](flash-and-boot.md#application-image-check), BL2 starts the other slot. This is the only case in which an unconfirmed image starts again. When both slots are damaged, BL2 prints `BL2 INVALID APP` and stops.
- BL2 checks one image on each start and two after damage. The time depends on the image size.
- The checks detect damage. The SDK has no image signing, encryption or protection against older versions. Verify an update in the application before `sf_ota_finish`.
- Settings and files are shared by both images. The previous image has to understand the data that the new one wrote.

### Check updates on your board

SF32LB57-LCD passes steps 1 to 4 and 8, and step 5 with 100 hardware resets at random times in place of a power cut. Power cuts and step 7 are not tested there.

On Mosaico the updates, the rollback and the settings survive more than 500 supply cuts at random times, at 48 MHz and at 240 MHz. In 260 of them, each start also compares an 8 KB file in `files` with the contents written before. Steps 3 and 7 are not tested on this board.

Use a board that you can reprogram over UART. The product and the addresses below are for SF32LB57-LCD. On a board that boots from MPI3, use your own product with `region: mpi3` and add `0x2000000` to each address.

1. Run `sdk.py flash sf32lb57_lcd_storage --port "$PORT"` and expect `Boot 1, slot 0, stable`.
2. Reset and expect `Boot 2, slot 1, trial`. Reset again and expect `Boot 3, slot 1, stable`.
3. Erase the start of the factory slot at `0x12020000` with a programmer and reset. The board has to start from slot 1. Both slots hold the same image, so only this step proves the alias.
4. Remove the call to `sf_ota_confirm` from the example and start over with step 1. The third start has to report `slot 0, rolled back`. The example installs its copy only when the counter starts at one, so first erase the settings, 16 KB at `0x12E22000`.
5. Restore the call and program the example again. Erase the settings as in step 4 before every attempt, because an interrupted installation is not repeated. Reset, wait for `Boot 1` and cut the power while the copy is written. The next start has to report the same slot as `stable`, or the other one as `trial` if the installation was complete. Then check that a warm reset, the reset pin and a power cycle all start the same slot.
6. Measure the longest erase and the delay that BL2 adds.
7. Repeat with your own product, in particular at 240 MHz and while HCLK changes, with an active Bluetooth connection and with DMA transfers that read constants in NOR from slot 1.
8. Select `action: reset` and start the watchdog in your product. Cause a fault during one trial and let the watchdog expire during another. Both times the previous image has to start and open the watchdog again.

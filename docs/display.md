# Display and LVGL

A panel driver exposes an [`sf_display_t`](../components/display/display.h) by value. The view describes a pixel destination and borrows the open device. The application keeps its typed handle for brightness, power and shutdown. The [LVGL adapter](../components/lvgl_display/display.h) links only [Display](../components/display/) and [LVGL](../components/lvgl/). A new panel implements one of the two pixel interfaces below and uses the same `sf_lvgl_display_open` call.

| Mode | Pixel storage | Operation | LVGL rendering |
| --- | --- | --- | --- |
| `SF_DISPLAY_TRANSFER` | The receiving panel stores the image. The application supplies one or two strips. | `transfer.submit` sends a packed rectangle. | `PARTIAL` with optional overlap between rendering and transfer |
| `SF_DISPLAY_FRAMEBUFFER` | The controller scans one of the application's full frames. | With two frames, `framebuffer.present` exchanges front and back. A single frame needs no callback. | `DIRECT` with one presentation per updated frame |

## SF32LB57-LCD examples

Choose the connected module by linking the corresponding [BSP library](../components/boards/sf32lb57-lcd/BUILD.bazel). Both examples show brightness levels of 35%, 72% and 50%. The images below show the RGB565 output of the ARM firmware in [emulation](../tests/display/display_test.py).

| Module | Application | Buffers | Brightness |
| --- | --- | --- | --- |
| CO5300, 390 × 450 | [`sf32lb57_lcd_lvgl`](../examples/sf32lb57_lcd_lvgl/main.c) | Two 20-row SRAM strips, 15,600 bytes each | CO5300 register 0x51 |
| HTM-H070A20 A01, 1024 × 600 | [`sf32lb57_lcd_lvgl_dpi`](../examples/sf32lb57_lcd_lvgl_dpi/main.c) | Two PSRAM frames, 1,228,800 bytes each | GPTIM2 channel 2 on PA11 |

```sh
source ./export.sh
sdk.py build sf32lb57_lcd_lvgl
sdk.py build sf32lb57_lcd_lvgl_dpi
sdk.py flash sf32lb57_lcd_lvgl --dry-run
sdk.py -C examples/sf32lb57_lcd_lvgl -B build/sram build --mode sram
bazel test //tests:display --test_output=errors
```

Both examples run on bare metal and [set HCLK to 240 MHz](clock.md#change-hclk). By default they execute from NOR flash. Each `build/` directory contains the matching `ftab.bin`, `bootloader.bin`, `app.bin` and `flash.json`. The dry run verifies these files without opening a serial port.

With [`--mode sram`](build-and-configuration.md#select-the-boot-mode), the same application uses the HCPU SRAM layout. The command above writes the QSPI bundle to `examples/sf32lb57_lcd_lvgl/build/sram/` so the XIP files remain available. In either mode the QSPI driver reads pixels from SRAM strips and the DPI driver scans frames in PSRAM.

Use `sdk.py init ../my_ui --example sf32lb57_lcd_lvgl` to start a standalone QSPI project. Choose `sf32lb57_lcd_lvgl_dpi` for the 7-inch A01 module.

The QSPI image uses the SDK defaults. The DPI image supplies [its own `lv_conf.h`](../examples/sf32lb57_lcd_lvgl_dpi/config/lv_conf.h). Either display can use an [application-selected LVGL configuration](#configure-lvgl).

### Mosaico panel

[`mosaico_lvgl`](../examples/mosaico_lvgl/main.c) drives the 480 × 480 CO5300 module of the [Mosaico board](hardware-and-silicon.md#mosaico--sf32lb57-core-board). It runs LVGL animations with `lv_timer_handler()` in a FreeRTOS task and prints the number of frames every 15 seconds. From NOR it runs until the board is switched off. In SRAM mode it stops after the first 15 seconds and switches the panel off, because `sdk.py run` waits for the result.

```sh
sdk.py flash mosaico_lvgl --port "$PORT"
sdk.py run mosaico_lvgl --mode sram --port "$PORT"
```

Link `:i2c` and `:display` from `//components/boards/mosaico`, open I²C2 with `sf_mosaico_i2c_open(&bus)` and call `sf_mosaico_display_open(bus, &panel)`. The BSP powers the panel, resets it and selects `sf_co5300_h0214f002`. Drawing and LVGL work as for the QSPI panel of SF32LB57-LCD below. Size the strips with `SF_MOSAICO_WIDTH`, where two rows take 1,920 bytes. Close the panel with `sf_mosaico_display_close(panel)` before `sf_i2c_close(bus)`.

- The module does not answer register reads. Open succeeds without a panel.
- The SRAM build has a code region of 256 KiB. To fit into it, the example has [its own `lv_conf.h`](../examples/mosaico_lvgl/config/lv_conf.h) without a theme, because a theme links every widget. It uses about 190 KiB with GCC and 205 KiB with ATfE. The 48 pixel font alone takes about 90 KiB and fits only into NOR.
- The driver has no TE input, so fast full-screen changes can tear.

### QSPI with CO5300

![Emulated 390 by 450 CO5300 frame at 72 percent brightness](images/sf32lb57-lcd-lvgl-qspi.png)

Link the SF32LB57-LCD BSP targets `:i2c` and `:qspi` and the generic `//components/lvgl_display` target. Open I²C1 with `sf32lb57_lcd_i2c_open(&bus)`, then call `sf32lb57_lcd_qspi_open(bus, &panel)`. The BSP selects LCDC1, routes the ribbon and resets the module. The driver checks the three ID bytes `33 11 00` before programming the panel. Other IDs return `SF_ERR_NOT_SUPPORTED`.

Call `lv_init()` once before attaching a display. This example draws a title on an open panel and waits for the last transfer before adjusting brightness.

```c
#include "components/co5300/co5300.h"
#include "components/lvgl_display/display.h"

static _Alignas(4) uint16_t strip[2][SF_SFLCM1P85_WIDTH * 20];

sf_err_t draw_title(sf_co5300_handle_t panel)
{
    sf_display_t display = sf_co5300_display(panel);
    sf_lvgl_config_t config = {
        .buffer = strip[0],
        .buffer2 = strip[1],
        .buffer_size = sizeof(strip[0]),
    };
    sf_lvgl_display_t ui = {0};
    sf_err_t err = sf_lvgl_display_open(&display, &config, &ui);
    if (err != SF_OK) {
        return err;
    }

    lv_obj_t *title = lv_label_create(lv_display_get_screen_active(ui.display));
    lv_label_set_text(title, "Hello, SF32LB57-LCD");
    lv_obj_center(title);
    lv_refr_now(ui.display);
    err = sf_lvgl_display_wait(&ui);
    sf_lvgl_display_close(&ui);
    return err == SF_OK ? sf_co5300_set_brightness(panel, 50) : err;
}
```

The adapter rounds invalidations **before drawing** to satisfy the two-pixel alignment on each axis. Each buffer must hold at least two full rows (1,560 bytes). With two buffers, LVGL renders the next strip while LCDC reads the previous one. Omit `buffer2` to save SRAM. In that case LVGL waits before drawing into the same strip again.

For synchronous drawing without LVGL, call `sf_co5300_write(panel, x, y, width, height, pixels)`. Supply even coordinates and dimensions from the top left, with word-aligned, tightly packed native-endian RGB565 in LCDC-readable memory. The source is reusable on return. Both paths use SDR quad data, up to 48 MHz writes and 2 MHz reads. TE stays disconnected, so transfers may intersect the panel's own refresh.

### DPI with HTM-H070A20 A01

![Emulated 1024 by 600 A01 framebuffer at 72 percent brightness](images/sf32lb57-lcd-lvgl-dpi.png)

Link [the DPI BSP, PSRAM preparation and heap libraries](../examples/sf32lb57_lcd_lvgl_dpi/BUILD.bazel). The [product](../examples/sf32lb57_lcd_lvgl_dpi/product.yaml) reserves 4 MiB of uncached PSRAM for LCDC. The example allocates two contiguous frames with `sf_malloc_dma(2 * SF_HTM_H070A20_BYTES, SF_MEM_EXTERNAL, SF_MEM_MASTER_LCDC)`. Check the allocation and initialize the frames before starting scanout. The timing profile also provides two aligned 4 KiB scratch lines in internal SRAM.

Call `sf32lb57_lcd_dpi_open(bus, front, back, SF_HTM_H070A20_BYTES, &panel)`. The size argument describes **each** frame. LCDC starts on `front` with the backlight off. The view provides both addresses, dimensions, format and byte stride.

```c
#include "components/lcdc/dpi.h"
#include "components/lvgl_display/display.h"

sf_err_t attach_ui(sf_lcdc_dpi_handle_t panel, sf_lvgl_display_t *ui)
{
    sf_display_t display = sf_lcdc_dpi_display(panel);
    return sf_lvgl_display_open(&display, NULL, ui);
}
```

LVGL draws into the back frame first. The adapter submits it once, after the last dirty area. LCDC updates the layer source and waits for two fresh line-1 markers before releasing the old front. This allows a complete scan interval after the update. Before drawing again, LVGL synchronizes unchanged areas from the displayed image. On timeout, underrun or overflow the controller restarts on the previous front. The adapter restores the writable back before the next redraw.

Pass `NULL` for `back` to use one live frame. Writes can be visible during scanout. `sf_lcdc_dpi_wait_frame(panel)` waits for the next line-1 marker in this mode. With either layout, LCDC expands RGB565 to RGB888 on the parallel interface at a 48 MHz pixel clock. After the first frame, call `sf32lb57_lcd_dpi_set_brightness(panel, percent)` for the 100 kHz PWM backlight.

## Configure LVGL

Add `@sifli_sdk//components/lvgl` to the `deps` of each application library that includes `"lvgl.h"`. Add `@sifli_sdk//components/lvgl_display` to connect LVGL to an SDK display. With these dependencies alone the project uses LVGL **9.4.0** and the [SDK header](../components/lvgl/defaults/lv_conf.h).

### Select one source for the project

All images share one LVGL source tree. Only the root module can select it. Omit the selection for the SDK default, or choose **one** of `release`, `archive` and `local`. The application keeps the same `BUILD.bazel` dependencies and [per-image configuration](#select-a-header-for-one-image) in all three cases.

In a standalone QSPI project, add the [extension](build-and-configuration.md#third-party-sources) to `MODULE.bazel`. In a standalone DPI project, `sdk.py init` includes [`deps.MODULE.bazel`](../examples/sf32lb57_lcd_lvgl_dpi/deps.MODULE.bazel), which already declares the extension and contains the three choices. Uncomment one there. Building the example inside the SDK uses the SDK's own root module.

```starlark
lvgl = use_extension("@sifli_sdk//components/lvgl:extensions.bzl", "lvgl")
```

**SDK release.** Choose a version from the [release table](../components/lvgl/extensions.bzl). The SDK supplies its checksum, archive layout and patches.

```starlark
lvgl.release(version = "9.3.0")
```

**Archive.** Use this for an unlisted version or a fork. This example fetches the upstream 9.4.0 archive directly and requests one patch explicitly. For a fork, pin the URL to a commit, set `sha256` to the 64 hexadecimal digits of the archive's SHA-256 digest and adjust `strip_prefix` to the directory containing `lvgl.h`. Omit the prefix if the header is at the archive root. Specify `type` when the URL lacks a recognizable archive suffix.

```starlark
lvgl.archive(
    url = "https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v9.4.0",
    sha256 = "932c864de98431b38c5758a87f1de12bbee7b76943b8312bcf13d2f29ac14627",
    strip_prefix = "lvgl-9.4.0",
    type = "tar.gz",
    patches = ["@sifli_sdk//components/lvgl:tlsf.patch"],
)
```

**Local checkout.** Point to a source directory using an absolute path or a path relative to the root project's `MODULE.bazel`. With the application and LVGL in sibling directories, use

```starlark
lvgl.local(path = "../lvgl")
```

Rebuild with `bazel build //:firmware` from the application directory after editing the checkout. For shared builds, an archive with a pinned checksum lets everyone use the same bytes.

### Supply a BUILD file and patches

All three choices accept `build_file` and `patches` independently. For example, a fork with a different source layout can use the following selection.

```starlark
lvgl.local(
    path = "../lvgl",
    build_file = "//third_party:lvgl.BUILD.bazel",
    patches = ["//third_party:render.patch"],
)
```

Export those files from the application's `third_party/BUILD.bazel` with `exports_files(["lvgl.BUILD.bazel", "render.patch"])`.

- `build_file` replaces the [SDK's upstream BUILD file](../components/lvgl/upstream.BUILD.bazel) at the root of the generated repository. The [SDK library](../components/lvgl/BUILD.bazel) expects a public `filegroup` named `sources` containing the C sources and a public `cc_library` named `headers` exposing `lvgl.h` and its includes. The SDK compiles those sources with each image's header. A fork must preserve the LVGL APIs its consumers use.
- `patches` lists patch files in application order. Use paths such as `a/src/...` and `b/src/...` for `-p1`. A release applies its SDK patches first. Archives and local checkouts receive only the patches you request.

Without patches, `local` uses the checkout directly. With patches, the SDK uses `uv` and Python 3.14 to copy the source tree into Bazel's output directory. Bazel applies patches to that copy and leaves the checkout untouched.

### Select a header for one image

The [DPI project](../examples/sf32lb57_lcd_lvgl_dpi/BUILD.bazel) illustrates the complete setup. Place the header in `config/lv_conf.h` alongside the application's `BUILD.bazel`. Export it as `lv_conf.h` and select the library in the existing `firmware_application` call.

```python
cc_library(
    name = "lv_conf",
    hdrs = ["config/lv_conf.h"],
    strip_include_prefix = "config",
    visibility = ["//visibility:public"],
)

firmware_application(
    plan = PLAN,
    app = firmware_image(
        deps = [":application"],
        configs = {"lvgl": ":lv_conf"},
    ),
)
```

The [image transition](build-and-configuration.md#image--product-rules) gives LVGL, the display adapter and all users of `lvgl.h` the same header. Keep the header library independent of LVGL. Setting LVGL macros only on the application can give its code and the library incompatible data layouts. Omit the `lvgl` key to use the SDK header for an image.

The selected file replaces the SDK header. For a complete replacement, keep the `LV_CONF_H` include guard. Omitted options take the selected upstream release's defaults. Start with either header below and edit the native LVGL macros.

| Header | `LV_MEM_SIZE` | Enabled Montserrat sizes |
| --- | --- | --- |
| [SDK default](../components/lvgl/defaults/lv_conf.h) | 64 KiB | 14, 20, 28, 36, 48 |
| [DPI application](../examples/sf32lb57_lcd_lvgl_dpi/config/lv_conf.h) | 48 KiB | 14, 28 |
| [Mosaico application](../examples/mosaico_lvgl/config/lv_conf.h) | 64 KiB | 20, 28 |

To extend the SDK defaults instead, add `deps = ["@sifli_sdk//components/lvgl:defaults"]` to the `lv_conf` header library. Include the qualified SDK header before changing individual values. Use a separate guard for the wrapper so the included header can define `LV_CONF_H`.

```c
#pragma once
#include "components/lvgl/defaults/lv_conf.h"

#undef LV_MEM_SIZE
#define LV_MEM_SIZE (48U * 1024U)
```

Both examples use RGB565 and the simple theme. The [demo](../components/lvgl_demo/demo.c) needs Montserrat 14 and 28. Its gradients also use RGB888 drawing support. The LVGL pool is separate from the SRAM strips or PSRAM frames supplied by the application.

The [source list](../components/lvgl/upstream.BUILD.bazel) supports the software renderer, built-in allocator and `LV_OS_NONE` on all SDK runtimes. Changing the firmware runtime does not switch LVGL's OS port. Keep LVGL calls on one UI owner. Optional backends require corresponding source files and dependencies in the build.

## Refresh and lifetime

1. Open I²C1 once. Both BSPs borrow it to drive the AW9523 reset output P1.7 at address `0x59`. RGB and display clients share a lock for port updates. Serialize board opens and closes.
2. Choose one module. Both require LCDC1. The [SiFli board guide](https://wiki.sifli.com/en/board/sf32lb57x/SF32LB57-DevKit-LCD.html) describes the connectors. QSPI uses PA29 for CS, PA31 for CLK and PA39, PA38, PA37, PA30 for D0–D3. DPI uses the [RGB888 route](../components/boards/sf32lb57-lcd/dpi_pins.c) including PA51 for VSYNC. Leave conflicting SPI, camera and expansion clients idle. On board revision 1.0 PA11 also connects to WS2812B.
3. Initialize LVGL once. Zero-initialize `sf_lvgl_display_t` and keep it at a stable address. Open copies the view and borrows the buffers. Use one UI owner and leave LVGL's driver data to the adapter. Native LVGL user data remains available to the application.
4. Use `lv_refr_now(ui.display)` to render explicitly. For timers and animations, supply a millisecond source with `lv_tick_set_cb` or advance `lv_tick_inc` periodically and run `lv_timer_handler()` on the UI owner. LVGL automatically waits before buffer reuse. The final job may remain outstanding when rendering returns. Call `sf_lvgl_display_wait(&ui)` before changing brightness, accessing the device directly or checking the final result.
5. LCDC1 uses interrupt priority 5. Under an RTOS the waiting task [sleeps](drivers.md#synchronous-waits). The driver also supports a bounded polling wait if an interrupt is masked or missed. Only the completion status crosses into the UI from the interrupt. The UI owner handles LVGL calls, including the flush acknowledgement.
6. On failure, `ui.error` records the first observed error and submissions pause. After device recovery, `sf_lvgl_display_retry(&ui)` requests a full repaint. A successful repaint needs a subsequent refresh. The [host tests](../components/lvgl_display/display_test.c) exercise rejected and failed jobs, retries, and deletion with a pending flush.
7. Stop UI work and call `sf_lvgl_display_close(&ui)`. Deleting the native display also drains outstanding work. Call `lv_deinit()` when the last LVGL client finishes. Use the matching BSP close, `sf32lb57_lcd_qspi_close(panel)`, `sf32lb57_lcd_dpi_close(panel)` or `sf_mosaico_display_close(panel)`. Keep the bus and scanout memory alive until close succeeds. Retry a failed close with the same handle. Release the allocation with `sf_free` and close I²C after its last client.

## Implement a display

Link `//components/display` and return a view from the typed driver. A GUI, a test or a raw drawing client can use the same view. The driver controls device lifetime. The view has no registry or allocation. It describes native RGB565, RGB888 or ARGB8888. The two SF32LB57-LCD drivers use RGB565.

- **Transfer.** Set `align_x` and `align_y` in pixels. Zero and one both allow unrestricted updates. The origin and extent must meet the alignment. Copy the rectangle before returning from `submit` and retain the packed pixels only until completion.
- **Framebuffer.** Set `pixels` to the current front and `stride` to bytes per row. With a second frame set `pixels2` to the writable back and provide `present`. A successful completion releases the former front. Failure leaves the submitted back writable. Acquire a fresh view from the idle driver when switching producers.
- **Completion.** Serialize access through one producer. Accept at most one job at a time. Return an immediate error without calling `done`, or return `SF_OK` and call `done(user, result)` exactly once. Completion may occur before submission returns, in an interrupt or in `wait`. Keep callbacks short and nonblocking.
- **Waiting.** Omit `wait` only for inline completion. Otherwise drain the job and its callback before returning, including on faults. Return `SF_OK` when idle. The completion result remains authoritative when the interrupt has already finished. Abort any outstanding memory access before releasing a failed job's buffer.

## Reuse on a custom board

| Library | Scope |
| --- | --- |
| [`//components/display`](../components/display/display.h) | Header-only pixel view, rectangles, formats and completion contract. |
| [`//components/lcdc`](../components/lcdc/lcdc.h) | `sf_lcdc_open(&sf_lcdc1, &config, &lcd)` opens SF32LB57 HCPU QSPI. Use `sf_lcdc_write_rgb565_async` and `sf_lcdc_wait` for asynchronous pixel transfers. |
| [`//components/co5300`](../components/co5300/co5300.h) | `sf_co5300_open(lcd, &sf_co5300_sflcm1p85, &panel)` borrows an initialized QSPI controller exclusively. The second argument selects one of the [supported modules](../components/co5300/co5300.h). Close the panel before the controller. |
| [`//components/lcdc:dpi`](../components/lcdc/dpi.h) | `sf_lcdc_dpi_open(&sf_lcdc1, &config, &dpi)` accepts timing, polarity, one or two frames and two scratch lines. |
| [`//components/htm_h070a20`](../components/htm_h070a20/htm_h070a20.h) | `sf_htm_h070a20_open(&sf_lcdc1, front, back, bytes, &dpi)` supplies the A01 timing and scratch lines. Use `sf_lcdc_dpi_close` for this direct open. |
| [`//components/lvgl`](../components/lvgl/BUILD.bazel) | [Native LVGL](https://docs.lvgl.io/9.4/details/main-modules/display/setup.html) with software drawing and the [image's selected configuration](#configure-lvgl). |
| [`//components/lvgl_display`](../components/lvgl_display/display.h) | Adapts either Display mode to a native `lv_display_t`. Keeps all LVGL calls on the UI owner. |

Keep routing, power and hardware reset in board or application code. Match the panel's timing, color order and reset requirements.

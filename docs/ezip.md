# Compressed images with EZIP

The EZIP decoder of the SF32LB52 and SF32LB57 HCPU unpacks images and the frames of [animations](#animations) into memory while the CPU sleeps or does other work. The compressor turns PNG and GIF files into streams for it. The build runs it for the images of an application, and [`sdk.py ezip`](#compress-outside-a-build) runs it on its own.

The compression is lossless. Only the conversion to RGB565, gray or alpha drops colors. The compressor decodes each result once and compares it with the converted pixels.

## Add images to an application

List PNG files in `ezip_images` and depend on it like on any C library.

```starlark
load("@sifli_sdk//components/ezip:defs.bzl", "ezip_images")

ezip_images(
    name = "icons",
    srcs = ["badge.png"],
)
```

`badge.png` gives the header `badge.ezip.h` with the constant array `ezip_badge`. The name of a file becomes part of a C name, so it starts with a letter and holds letters, digits and underscores. All PNG color types, depths and interlaced files work. Samples with 16 bits keep their high byte.

| Attribute | Default | Effect |
| --- | --- | --- |
| `format` | `auto` | Format of the decoded pixels, see below |
| `block_rows` | `0` | A power of two divides the image into blocks of so many rows. The decoder then skips the blocks above an area |
| `effort` | `2` | `1` is quick, `3` searches longest |
| `clear_transparent` | `False` | Drops the color of fully transparent pixels |

### Choose a format

| Format | Bytes per pixel | Memory order |
| --- | --- | --- |
| `rgb565` | 2 | Native halfword |
| `argb8565` | 3 | Native RGB565 halfword, alpha |
| `rgb888` | 3 | Blue, green, red |
| `argb8888` | 4 | Blue, green, red, alpha |
| `l8` | 1 | Luminance |
| `a8` | 1 | Alpha |
| `al88` | 2 | Luminance, alpha |

`auto` takes the format with the smallest stream among those that keep every pixel. The result is `rgb888`, `argb8888`, `l8` or `al88`. Name a format if the display or the graphics library needs a certain one. Images with up to 256 colors can use a palette inside the stream. They decode to `argb8888`, so only `auto` and `argb8888` use palettes.

`rgb565`, `rgb888` and `l8` hold no alpha. The compressor rejects images with transparent pixels for them.

### Trade size for speed

- **Clear transparent pixels.** Drawing tools often leave colors under pixels with an alpha of zero. `clear_transparent = True` saves about 8% on a set of 30 small icons. Keep the default if the application uses these colors.
- **Use blocks only for areas.** Blocks of 16 rows make the same icons 7% larger. A solid stream also decodes areas, but the decoder works through all rows above them.
- **Lower the effort while images change.** On a desktop computer, an icon takes one to a few seconds and a photo of 480×272 pixels about 30 seconds at the default effort. Effort 1 takes a third of the time for files that are about 1% larger. Each frame of an [animation](#animations) counts as an image of its own area, and several processor cores share the frames. Bazel compresses each image once and keeps the result.

## Animations

`ezip_images` also takes GIF files and PNG files with frames (APNG). `ezip_animation` joins still PNG files of the same size.

```starlark
load("@sifli_sdk//components/ezip:defs.bzl", "ezip_animation", "ezip_images")

ezip_images(
    name = "icons",
    srcs = ["spinner.gif"], # spinner.ezip.h with ezip_spinner
)

ezip_animation(
    name = "run", # run.ezip.h with ezip_run
    srcs = ["run0.png", "run1.png", "run2.png"],
    delay_ms = 40,
    plays = 3,
)
```

The compressor draws each picture of the file as a browser does, with transparency and disposal. It then stores only the rectangle that changes from one picture to the next. Equal pictures become one frame with a longer delay. All frames share one format and one palette, which `format = "auto"` picks as for images. Animations have no `block_rows`.

An animation decodes frame by frame:

```c
#include "components/ezip/ezip.h"
#include "components/runtime/time.h"
#include "spinner.ezip.h"
#include <string.h>

enum { SIZE = 48 };
static uint32_t picture[SIZE * SIZE], area[SIZE * SIZE];

sf_err_t play(sf_ezip_handle_t ezip)
{
    sf_ezip_info_t info;
    sf_err_t err = sf_ezip_get_info(ezip_spinner, &info);
    for (uint32_t n = 0; err == SF_OK && n < info.frames; ++n) {
        sf_ezip_frame_t frame;
        err = sf_ezip_get_frame(ezip_spinner, n, &frame);
        if (err == SF_OK) {
            err = sf_ezip_decode_frame(ezip, ezip_spinner, n, area, sizeof(area));
        }
        if (err == SF_OK) {
            for (unsigned y = 0; y < frame.area.height; ++y) {
                memcpy(&picture[(frame.area.y + y) * SIZE + frame.area.x],
                       &area[y * frame.area.width], frame.area.width * sizeof(*area));
            }
            sf_sleep_ms(frame.delay_ms);
        }
    }
    return err;
}
```

- **The application keeps the time.** The decoder works through one frame without the CPU and then stops. It does not wait for the delay and does not start the next frame, so the application starts each one. `info.plays` holds the number of plays that the file asks for, and 0 stands for an endless animation.
- **The pixels of a frame cover its area only.** Copy the packed rows into the picture, or send the area to a display that keeps the rest.
- **Frames decode in any order.** An area builds on the pictures before it, so start at frame 0 to get the right picture. The first frame covers the whole picture, and the compressor never needs blending.
- **Still images can decode between two frames.** `sf_ezip_decode_frame_async()` and `sf_ezip_cancel()` work as for images.

The driver plays files in the EZIPA format of other tools too. Those can ask for blending or a cleared area after a frame. `sf_ezip_get_frame()` reports both in `blend` and `dispose`, and the application carries them out.

## Decode

[`examples/ezip`](../examples/ezip/) decodes an icon, a screen, an area of it and an animation on SF32LB57-LCD, SF32LB52-LCD, Mosaico and Nano.

```c
#include "badge.ezip.h"
#include "components/ezip/ezip.h"

static uint32_t pixels[64 * 64];

sf_err_t show_badge(void)
{
    sf_ezip_handle_t ezip;
    sf_err_t err = sf_ezip_open(&ezip);
    if (err != SF_OK) {
        return err;
    }
    err = sf_ezip_decode(ezip, ezip_badge, NULL, pixels, sizeof(pixels));
    sf_err_t closed = sf_ezip_close(ezip);
    return err == SF_OK ? closed : err;
}
```

- `sf_ezip_get_info()` reads the size and the format of a stream. `sf_ezip_output_size()` gives the bytes of an image or of an area.
- An area gives packed rows without a gap. Pass `NULL` for the whole image.
- The stream and the pixels start at multiples of 4. The decoder writes whole words, so the output size is rounded up.
- `sf_ezip_decode()` sleeps until the pixels are complete. `sf_ezip_decode_async()` returns at once and reports the end from the interrupt. `sf_ezip_cancel()` waits for the end of the current image, because the decoder cannot stop within it.

The [`ezip` bus master](runtime-and-memory.md#heap-properties) must have access to both buffers. Internal SRAM and constant data in the NOR of the supported boards work without settings. For pixels in PSRAM, use an uncached region.

```yaml
components:
  memory:
    frame: {region: primary, size: 1048576, cache: uncached, masters: [ezip], reserved: true, allocator: frame}
```

Measured on SF32LB57-LCD with the stream in the NOR and pixels in SRAM. An application [starts at 48 MHz](clock.md).

| Image | Stream | HCLK 48 MHz | HCLK 240 MHz |
| --- | --- | --- | --- |
| 240×240 RGB565 | 11 KB | 3.1 ms | 1.5 ms |
| An area of 75×40 in it, blocks of 16 rows | | 0.6 ms | 0.4 ms |
| 64×64 ARGB8888 | 1 KB | 0.6 ms | 0.2 ms |
| A frame of an animation, about 40×40 ARGB8888 | 0.2 KB | 0.4 ms | 0.2 ms |

### Decode intact streams only

The decoder takes no limit for its output. A damaged stream can overwrite memory behind the pixels, even if the driver then reports an error. Check data that comes from outside the firmware, for example with [CRC1](peripherals.md#crc1), before it reaches the decoder.

The driver checks the table and the headers of the frames before it decodes a frame, because wrong offsets lead the decoder to any address. `SF_ERR_INVALID_ARG` reports such a stream.

Damage can also keep the decoder busy without an end. The driver then returns `SF_ERR_TIMEOUT`. On SF32LB57 it resets the decoder, and the next image works. SF32LB52 cannot reset a busy decoder safely, so later calls return `SF_ERR_BUSY` until the chip restarts.

## Compress outside a build

```sh
sdk.py ezip icons/*.png -o generated            # play.ezip.c and play.ezip.h for each file
sdk.py ezip screen.png --format rgb565 --binary # screen.ezip for a file system or a download
sdk.py ezip spinner.gif                         # An animation
sdk.py ezip run*.png --sequence run --delay 40  # run.ezip.c with one frame for each file
```

The options match the attributes of `ezip_images` and `ezip_animation`. Streams work on both SoCs by default. `--soc sf32lb52x` uses the larger window of SF32LB52 and makes small icons about 2% smaller. SF32LB57 rejects such streams with `SF_ERR_NOT_SUPPORTED`. `ezip_images` picks the window for the SoC of the image.

## How the compressor works

The stream holds deflate data over PNG filters. The [container](../components/ezip/ezipc/stream.py) describes the header and the blocks. The compressor searches for the smallest stream among those that the hardware accepts:

1. [`parse.py`](../components/ezip/ezipc/parse.py) finds the longest match for every distance in the window at every byte. It takes the cheapest path through all of them, measures the new costs of the symbols and repeats this. It also divides the data where another code table pays off.
2. [`optimize.py`](../components/ezip/ezipc/optimize.py) tries each row with each filter and compares the real costs of coding it after the rows before it. It keeps several candidates per row and compares the result with streams that have no filters.
3. [`deflate.py`](../components/ezip/ezipc/deflate.py) weighs the size of a code table against the size of the data.
4. [`stream.py`](../components/ezip/ezipc/stream.py) compares direct pixels with palettes of 2, 4 and 8 bits in several orders of the colors.

[`animation.py`](../components/ezip/ezipc/animation.py) describes the container of an animation. It codes a few frames in the two most promising formats, with and without filters, and takes the smallest result for all frames.

The search uses integer costs, so the same input gives the same stream on every computer.

### Limits of the hardware

The compressor keeps these limits. They are measured on SF32LB52 and SF32LB57.

| Limit | SF32LB52 | SF32LB57 |
| --- | --- | --- |
| Farthest match | 8192 bytes | 2048 bytes |
| Longest row for all filters. Longer rows take only the filter Sub or none | 4095 bytes | 1536 bytes |
| Rows of a block | A power of two | A power of two |
| Palettes | 2, 4 or 8 bits | 2, 4 or 8 bits |
| Palettes of 2 or 4 bits | Only the filter Sub or none, unless the last byte of a row holds one pixel | The same |
| Deflate blocks | Dynamic codes only | Dynamic codes only |
| Deflate blocks in a frame of an animation | One | One |

An image has up to 4096 pixels on each side.

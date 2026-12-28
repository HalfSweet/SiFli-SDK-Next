# Digital audio

The HCPU provides finite PDM microphone captures and I²S stereo transfers. Each controller has its own typed handle and static storage. Open the controller in task context. Route the pins and supply power to the microphone or codec before transferring samples. The drivers leave pin selection, peer configuration and clock-source startup to the caller.

| Controller | SF32LB52 | SF32LB57 |
| --- | --- | --- |
| `&sf_pdm1` | Capture | Capture |
| `&sf_pdm2` | — | Capture |
| `&sf_i2s1` | Receive and transmit | Receive |
| `&sf_i2s2` | — | Receive and transmit |

## PDM microphone capture

Link [`//components/pdm`](../components/pdm/pdm.h). The PDM controller decimates a 9.6 MHz crystal-derived source into 8, 16, 32 or 48 kHz PCM per channel. SF32LB52 uses a low-pass decimator. SF32LB57 uses cascaded half-band filters. The initial raw PGA gain code is `0x26` on both channels. Call `sf_pdm_set_gain(mic, left, right)` to select independent codes from 0 through 127.

```c
#include "components/pdm/pdm.h"

sf_err_t capture_block(int16_t samples[1600])
{
    const sf_pdm_config_t config = {.sample_rate_hz = 16000, .channels = SF_PDM_LEFT};
    sf_pdm_handle_t mic;
    sf_err_t err = sf_pdm_open(&sf_pdm1, &config, &mic);
    if (err != SF_OK) {
        return err;
    }
    err = sf_pdm_read(mic, samples, 1600);
    sf_err_t closed = sf_pdm_close(mic);
    return err == SF_OK ? closed : err;
}
```

`sf_pdm_read` accepts an even count of signed 16-bit samples. Each 32-bit FIFO word supplies two consecutive samples for `SF_PDM_LEFT` or `SF_PDM_RIGHT`. In `SF_PDM_STEREO`, each word supplies one left/right pair. A capture starts the microphone clock and filters afresh. Allow for settling at the beginning of each block.

### SF32LB57-LCD microphone

Use the **digital microphone wiring option** with PDM1 clock on PA56 and data on PA55. The analog microphone and bias supply share these pins. Check which parts are fitted before selecting the digital option.

Link [`//components/boards/sf32lb57-lcd:pdm`](../components/boards/sf32lb57-lcd/pdm.h) and `//components/boards/sf32lb57-lcd:i2c`. Open the shared bus once with `sf32lb57_lcd_i2c_open(&bus)`. Initialize `sf_pdm_handle_t mic = NULL;` and call `sf32lb57_lcd_pdm_open(bus, &config, &mic)`. The BSP asserts the AW9523B P0.4 power enable, waits at least 5 ms, verifies the physical logic level and routes the pads. It preserves the global port drive mode. An open-drain output needs a pull-up. The RGB LEDs and LCD reset can continue to use Port 1 on the same bus.

After a successful open, use `sf_pdm_set_gain` and `sf_pdm_read` directly. Quiesce users and call `sf32lb57_lcd_pdm_close(mic)` to stop the controller and restore both pads and the previous power-pin settings. If close fails, keep I²C1 open and retry with the same handle. If open fails and leaves a non-null handle, the rollback needs the same close retry. Release the bus after every client closes successfully.

The [SF32LB57-LCD example](../examples/sf32lb57_lcd_audio/main.c) records 100 ms of mono PCM and reports the peak absolute sample value over the last 75 ms. A silent or disconnected input can still produce samples.

## I²S

Link [`//components/i2s`](../components/i2s/i2s.h). Route BCK, LRCK and SDI for capture or SDO for playback. Use standard I²S timing and signed 16-bit stereo PCM. Each `sf_i2s_frame_t` holds a left and right sample. Pass the frame count to `sf_i2s_read` or `sf_i2s_write`. Use a separate call for each direction. The transmit path supplies timing during receive on a bidirectional controller. The SF32LB57 I²S1 receiver generates its own clock in master mode and rejects writes with `SF_ERR_NOT_SUPPORTED`.

| Clock source | Rates in Hz | Default BCLKs per channel |
| --- | --- | --- |
| `SF_I2S_CLOCK_XTAL` | 8000, 12000, 16000, 24000, 32000, 48000 | 25 |
| `SF_I2S_CLOCK_AUDIO_PLL` at 49.152 MHz | 8000, 12000, 16000, 24000, 32000, 48000 | 32 |
| `SF_I2S_CLOCK_AUDIO_PLL` at 45.1584 MHz | 11025, 22050, 44100 | 32 |

Check the peer's slot length. The 48 MHz crystal default produces **50 BCLKs per frame**. For a 64-BCLK codec, supply a running audio PLL at the required frequency and select the PLL source. The driver borrows the clock for the lifetime of the handle. Set `slot_bits` to request another width from 16 through 32. It must divide the number of serial peripheral clock ticks per channel exactly, with a BCLK divisor from 1 through 63. The peripheral clock runs at half the crystal frequency or one eighth of the PLL frequency. Set `slave = true` when the peer supplies BCLK and LRCK. The internal sample clock still needs the selected source.

```c
#include "components/i2s/i2s.h"

/* The caller supplies a running 49.152 MHz audio PLL. */
sf_err_t play(const sf_i2s_controller_t *controller, const sf_i2s_frame_t *frames, size_t count)
{
    const sf_i2s_config_t config = {
        .sample_rate_hz = 48000,
        .clock = SF_I2S_CLOCK_AUDIO_PLL,
        .slot_bits = 32,
    };
    sf_i2s_handle_t stream;
    sf_err_t err = sf_i2s_open(controller, &config, &stream);
    if (err != SF_OK) {
        return err;
    }
    err = sf_i2s_write(stream, frames, count);
    sf_err_t closed = sf_i2s_close(stream);
    return err == SF_OK ? closed : err;
}
```

## Ownership and verification

One owner opens and closes each instance. Quiesce all users before closing. A second open or a contested lock returns `SF_ERR_BUSY`. Each transfer resets the FIFO, polls with a finite per-word budget and stops the data path before returning. Allow gaps between calls. Timing depends on CPU load and interruption latency. A stalled FIFO returns `SF_ERR_TIMEOUT`, and an observed overflow or underrun returns `SF_ERR_IO`. Discard a failed capture. A failed write may have transmitted a prefix. Close turns off the clock of the controller.

```sh
source ./export.sh
sdk.py build sf32lb57_lcd_audio
bazel test //tests/audio:audio_test --test_output=errors
```

[Unicorn](../tests/audio/audio_test.py) runs the ARM firmware for both families. The model checks divider and filter settings, instance ownership, packing, timeouts, FIFO errors and retry. The SF32LB57-LCD model also checks power sequencing, held-low feedback, partial setup and restoration after I²C failures. Clock accuracy, channel order on the wire and acoustic behavior require a connected peer.

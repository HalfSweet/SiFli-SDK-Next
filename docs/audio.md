# Audio

An application plays and records through the **audio middleware** in [`//components/audio`](../components/audio/audio.h). It mixes several tracks into one output and shares one input between several readers. It has no thread and no heap of its own, so it runs the same way on bare metal, FreeRTOS and RTX5. A device joins as an endpoint. The SDK supplies the endpoint for the [speaker output and microphone input of the chip](#codec-endpoint).

| Target | Runs on | Role |
| --- | --- | --- |
| [`//components/audio`](../components/audio/audio.h) | Firmware and host | Outputs with tracks, inputs with readers, mixing, gains and the endpoint interfaces |
| [`//components/audio:codec`](../components/audio/codec.h) | SF32LB52 and SF32LB57 HCPU | The codec of the chip as a sink and a source |
| [`//components/audprc`](../components/audprc/audprc.h) | SF32LB52 and SF32LB57 HCPU | Audio processor: sample rings between memory and the codec on DMA |
| [`//components/audcodec`](../components/audcodec/audcodec.h) | SF32LB52 and SF32LB57 HCPU | Analog codec: references, audio PLL, output, microphone and volume |

The [PDM and I²S drivers](#pdm-microphone-capture) transfer finite blocks on their own, without the middleware.

## Play and record

Samples are signed 16-bit PCM in native byte order. A frame holds one sample per channel, left first. An `sf_audio_format_t` names the rate and one or two channels.

```c
#include "components/audio/audio.h"
#include "components/audio/codec.h"

/* 16 kHz in periods of 10 ms. */
static _Alignas(4) int16_t ring[2 * 160];
static int16_t queue[1600];
static sf_audio_output_t speaker;
static sf_audio_track_t voice;

sf_err_t say(const int16_t *pcm, size_t frames)
{
    const sf_audio_codec_config_t config = {
        .rate_hz = 16000, .playback = ring, .playback_samples = 320};
    const sf_audio_format_t mono = {16000, 1};
    const sf_audio_track_config_t track = {.format = mono, .buffer = queue, .frames = 1600};
    sf_audio_codec_handle_t codec;
    sf_err_t err = sf_audio_codec_open(&config, &codec);
    if (err != SF_OK) {
        return err;
    }
    err = sf_audio_output_open(&speaker, sf_audio_codec_sink(codec), &mono);
    if (err == SF_OK) {
        err = sf_audio_track_open(&speaker, &track, &voice);
        if (err == SF_OK) {
            err = sf_audio_track_write(&voice, pcm, frames, 1000, NULL);
            if (err == SF_OK) {
                err = sf_audio_track_drain(&voice, 1000);
            }
            (void)sf_audio_track_close(&voice);
        }
        (void)sf_audio_output_close(&speaker);
    }
    (void)sf_audio_codec_close(codec);
    return err;
}
```

The codec takes its DMA channels from the [pool of the image](#codec-endpoint), which the application initializes once at its start. The outputs, tracks, inputs and readers are objects of the caller. Zero-initialize them, keep them at a stable address and pass them to open. Each track and reader also takes its queue from the caller.

### Tracks

An **output** runs one sink and plays silence until a track has frames. A **track** is a queue of frames with its own format, gain and priority.

- `sf_audio_track_write` copies frames to the queue. It sleeps while the queue is full, for at most `wait_ms` without any progress, and reports the frames that it queued.
- A track begins to play when `start_frames` are queued, by default half of the queue. When the queue runs empty, the track counts an underrun and gathers `start_frames` again.
- `sf_audio_track_drain` plays the rest of the queue and returns when the sink has played the last frame. The end of a stream is no underrun.
- `sf_audio_track_pause` fades the track out within one period and keeps its queue. `sf_audio_track_flush` drops the queue.
- `sf_audio_track_get_status` reports the queued frames, the underruns and whether the track plays.

One task at a time operates a track. Different tracks are independent, so one task can feed music while another plays a prompt.

### Mixing and gains

The output adds the tracks that play and clips the sum to 16 bits. Gains are hundredths of a decibel: `SF_AUDIO_GAIN_UNITY` is 0, `-600` halves the amplitude and `SF_AUDIO_GAIN_MUTE` silences. The mixer rounds a gain to half a decibel.

- Each track has a gain of at most 0 dB. `sf_audio_track_set_gain` changes it while the track plays.
- `sf_audio_output_set_gain` sets the volume of everything. It uses the volume of the sink when there is one, and scales the samples otherwise.
- A playing track with a `duck` gain turns every track of a lower `priority` down by that gain. A chime with `.priority = 1, .duck = -1200` lowers the music by 12 dB while it sounds.
- Every change of gain, the start of a track and a pause take one period as a ramp, so they do not click.
- A mono track plays on both sides of a stereo output. A stereo track is averaged for a mono output.
- A track has the rate of its output. Another rate returns `SF_ERR_NOT_SUPPORTED`. Convert the rate before the write.

### Recording

An **input** runs one source and copies every period to the **readers** that are open on it. Each reader has its own queue and format.

```c
static int16_t heard[1600];
static sf_audio_input_t microphone;
static sf_audio_reader_t ear;

sf_err_t listen(sf_audio_codec_handle_t codec, int16_t *pcm, size_t frames)
{
    const sf_audio_format_t mono = {16000, 1};
    const sf_audio_reader_config_t reader = {.format = mono, .buffer = heard, .frames = 1600};
    sf_err_t err = sf_audio_input_open(&microphone, sf_audio_codec_source(codec), &mono);
    if (err != SF_OK) {
        return err;
    }
    err = sf_audio_reader_open(&microphone, &reader, &ear);
    if (err == SF_OK) {
        err = sf_audio_reader_read(&ear, pcm, frames, 1000, NULL);
        (void)sf_audio_reader_close(&ear);
    }
    (void)sf_audio_input_close(&microphone);
    return err;
}
```

`sf_audio_reader_read` sleeps while the queue is empty, for at most `wait_ms` without any progress. A reader that falls behind loses only its own frames: a period that does not fit is cut, and `sf_audio_reader_get_status` counts the frames in `dropped`. This lets a speech recognizer and a recorder listen to the same microphone.

### Context and timing

The endpoint calls the middleware once per period, on hardware from an interrupt at NVIC priority 5. The callback mixes one period from the queues or copies one period to them, and wakes the tasks that wait. Open, close, write, read, drain and the gain of an output belong to task context. The status of a track or a reader and the gain, pause and flush of a track never wait.

A period of about 10 ms suits speech and music. A frame waits in the queue of its track and then for the delay of the sink, which is two periods for the codec. Close the tracks before their output and the readers before their input, otherwise the close returns `SF_ERR_BUSY`.

## Endpoints

A playback device is an `sf_audio_sink_t` and a recording device an `sf_audio_source_t`. Each is a context pointer with a `start` and a `stop` function. The middleware copies the view and leaves the device itself to its owner.

```c
typedef void (*sf_audio_render_t)(void *user, int16_t *pcm, size_t frames);

typedef struct {
    void *context;
    sf_err_t (*start)(void *context, const sf_audio_format_t *format, sf_audio_render_t render,
                      void *user);
    sf_err_t (*stop)(void *context);
    sf_err_t (*set_gain)(void *context, int16_t gain);
    uint8_t delay_periods;
} sf_audio_sink_t;
```

- `start` checks the format, returns `SF_ERR_NOT_SUPPORTED` for one that the device cannot play and begins to call `render` once per period. `render` fills exactly `frames` frames. The device chooses the length of a period.
- `stop` returns when no `render` call runs or starts any more.
- `set_gain` is optional and sets the volume of the device itself.
- `delay_periods` tells how many more `render` calls pass until a rendered period has been played to its end. Drain waits for them.

A source calls `capture(user, pcm, frames)` once per period in the same way. The memory belongs to the source again after the call. An I²S link, a Bluetooth stream or a file writer joins the middleware with these two structures.

## Codec endpoint

Link [`//components/audio:codec`](../components/audio/codec.h) for the speaker output and the microphone input of the chip. Both are mono and share one rate.

| Rates in Hz | Sample clock |
| --- | --- |
| 8000, 12000, 16000, 24000, 32000, 48000 | 48 MHz crystal |
| 11025, 22050, 44100 | Audio PLL of the codec at 44.1 MHz, tuned and locked by open |

The image reserves one DMA channel for each direction and lists both controllers that its code opens:

```yaml
images:
  app:
    core: hcpu
    peripherals: [audcodec, audprc]
    components:
      dma:
        playback: {channel: dma1_ch1}
        capture: {channel: dma1_ch2}
```

Pass `bindings = {"dma": dma_bindings}` to `firmware_image` and call `sf_dma_init(app_dma_channels)` once, as for every [DMA pool](drivers.md#reserve-a-pool).

- **Rings**: `sf_audio_codec_open` takes a ring of two periods for each direction in use. A ring lies in memory that DMA can reach, is aligned to four bytes and holds a multiple of 4 up to 32764 samples. A period of 10 ms at 16 kHz takes a ring of 320 samples. A direction without a ring stays off.
- **Start**: Open powers the references, the PLL when the rate needs it, the output and the microphone, in about 50 ms. A PLL that does not lock returns `SF_ERR_TIMEOUT`. The output stays muted until `sf_audio_output_open` plays.
- **Volume**: The sink has the volume of the output stage, from -36 dB to 0 dB in steps of 0.5 dB, and mutes below. `sf_audio_codec_set_mic_gain` takes a digital gain from -60 dB to 30 dB, which starts at 0 dB and follows the fixed gain of the microphone amplifier.
- **Equalizer**: `sf_audio_codec_set_equalizer` puts a chain of [second-order sections](#equalizer) in front of the output, up to 10 on SF32LB52 and 16 on SF32LB57.
- **Amplifier**: A speaker amplifier belongs to the board. Turn it on after `sf_audio_output_open` and off before `sf_audio_output_close`.
- **Late interrupts**: DMA stops a ring whose period interrupt comes more than one period late. The endpoint starts the ring over with silence, which costs up to two periods of sound, and `sf_audio_codec_restarts` counts it. Keep interrupts masked for less than a period.
- **Sleep**: The chip stays out of [light sleep](power.md) while a stream runs.

Stereo tracks play as the average of both channels. Close the output and the input before `sf_audio_codec_close`, which powers the codec down.

The [`audio` example](../examples/audio/main.c) plays a 500 Hz tone as music, adds a 1 kHz chime every three seconds that lowers the music by 12 dB, and logs the peak level of the microphone, the underruns and the restarts once per second. It builds for SF32LB57-LCD and SF32LB52-LCD and leaves the speaker amplifier to the board.

```sh
sdk.py build audio
sdk.py build audio --target sf32lb52-lcd
```

### Equalizer

The audio processor filters the samples of the output in hardware before they reach the codec. Each section of the equalizer computes

```text
y[n] = b0 x[n] + b1 x[n-1] + b2 x[n-2] - a1 y[n-1] - a2 y[n-2]
```

Design the sections for the rate of the codec. `SF_AUDPRC_EQ_STAGE(b0, b1, b2, a1, a2)` writes one section from the coefficients of the transfer function `(b0 + b1 z⁻¹ + b2 z⁻²) / (1 + a1 z⁻¹ + a2 z⁻²)`.

```c
/* At 16 kHz: 6 dB less around 1 kHz and 6 dB more around 100 Hz. */
static const uint32_t voice[] = {
    SF_AUDPRC_EQ_STAGE(0.893867433, -1.454610722, 0.680591867, -1.454610722, 0.574459300),
    SF_AUDPRC_EQ_STAGE(1.019374046, -1.959555547, 0.941693413, -1.959555547, 0.961067459),
};

sf_err_t err = sf_audio_codec_set_equalizer(codec, voice, 2);
```

- **Words**: A section takes `SF_AUDPRC_EQ_WORDS` register words in the order `b0`, `b1`, `-a1`, `b2`, `-a2`. A word is a signed 24-bit number with 21 fractional bits, so a coefficient lies between -4 and 4. A table that the vendor tool SiFli_EQ exports holds these words and passes as it is. `SF_AUDPRC_EQ_STAGE` gives the words of the tool for the same coefficients: half a step rounds up, and a coefficient beyond the range takes the nearest word.
- **Use**: Set the equalizer while the output is closed. The endpoint copies the table, and each `sf_audio_output_open` starts both sides of the codec with it from cleared filters. While the output is open, the call returns `SF_ERR_BUSY`.
- **Off**: The equalizer is bypassed after `sf_audio_codec_open` and after a call with 0 stages.
- **Errors**: More sections than the chip has or a word beyond 24 bits return `SF_ERR_INVALID_ARG`. `sf_audio_output_open` returns `SF_ERR_TIMEOUT` when the equalizer does not report its cleared filters within 20 ms.

### Audio processor and codec drivers

The endpoint combines two drivers. Use them directly for another routing. The [LL headers](../components/ll/) `ll_audprc.h` and `ll_audcodec.h` reach the remaining channels and the rate converter.

- [`//components/audcodec`](../components/audcodec/audcodec.h): `sf_audcodec_open(&sf_audcodec, &config, &codec)` takes a rate and the directions. It starts the output muted, then the microphone. Close turns every analog part off before it resets the codec. `sf_audcodec_set_dac_gain`, `sf_audcodec_set_adc_gain` and `sf_audcodec_mute_dac` work while samples flow. The sequences and analog settings follow the vendor HAL for a 3.3 V analog supply.
- [`//components/audprc`](../components/audprc/audprc.h): `sf_audprc_open(&sf_audprc, rate, &prc)` selects the sample clock. `sf_audprc_start_playback` and `sf_audprc_start_capture` each take a ring and a period callback, lease one DMA channel and run until the matching stop. Playback channel 0 feeds both sides of the codec at 0 dB without the rate converter. `sf_audprc_set_equalizer` keeps a copy of the [equalizer sections](#equalizer) for the playback streams that start after it. Capture channel 0 takes the first converter of the codec. The stop of the last stream empties both paths.

The FIFOs of the audio processor hold 32-bit words with two mono samples each, the earlier one in the low half. Their [DMA requests](drivers.md#use-a-lease) are `SF_DMA_AUDPRC_TX0 + n` for playback channel `n` and `SF_DMA_AUDPRC_RX0 + n` for capture channel `n`.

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

## PDM and I²S ownership

One owner opens and closes each instance. Quiesce all users before closing. A second open or a contested lock returns `SF_ERR_BUSY`. Each transfer resets the FIFO, polls with a finite per-word budget and stops the data path before returning. Allow gaps between calls. Timing depends on CPU load and interruption latency. A stalled FIFO returns `SF_ERR_TIMEOUT`, and an observed overflow or underrun returns `SF_ERR_IO`. Discard a failed capture. A failed write may have transmitted a prefix. Close turns off the clock of the controller.

## Verification

```sh
source ./export.sh
sdk.py build audio sf32lb57_lcd_audio
bazel test //components/audio:audio_test //tests/audio:all //tests/audio/codec:all --test_output=errors
```

The [host test](../components/audio/audio_test.c) clocks a sink and a source by hand. It checks the start level, fades, underruns, drain with the delay of the sink, pause, flush, gains, clipping, ducking by priority, channel conversion and two readers with a full queue.

The [codec test](../tests/audio/codec/codec_test.py) runs the firmware of both families in Unicorn with models of the codec, the audio processor and DMA, and delivers the DMA interrupts. It plays and records through the endpoint and compares the samples of every period. It checks the order of the analog start and stop, the tuning and a refused lock of the PLL, a PLL that never locks, the clock selection of each rate family, mute and volume codes and a late period interrupt. It checks the steps, the stage count and every coefficient word of the equalizer, an equalizer that does not clear, and the bypass of the streams without one. The words of two sections equal those that SiFli_EQ 1.1.6 exports for the same filters. The last stop must empty the paths of the audio processor. Close must switch every analog part off before the reset and leave the clocks and the crystal buffer off. Sound level, noise, the lock of the PLL, the microphone bias, the frequency response of the equalizer and the amplifier of a board need hardware.

[Unicorn](../tests/audio/audio_test.py) runs the ARM firmware of the PDM and I²S drivers for both families. The model checks divider and filter settings, instance ownership, packing, timeouts, FIFO errors and retry. The SF32LB57-LCD model also checks power sequencing, held-low feedback, partial setup and restoration after I²C failures. Clock accuracy, channel order on the wire and acoustic behavior require a connected peer.

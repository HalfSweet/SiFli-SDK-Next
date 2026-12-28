# GPADC and die temperature

GPADC works on SF32LB52 and SF32LB57. SF32LB52 also has a temperature sensor, which shares the
analog bandgap. The [Nano example](../examples/nano_analog/main.c)
reads the battery monitor and temperature sensor without routing any pins. Build it with
`sdk.py build nano_analog`. The global variables `vbat_raw` and `die_millicelsius` hold the
two successful readings for inspection in a debugger.

| HCPU | External inputs | Internal `SF_GPADC_VBAT` | Slots per scan | ADC timing |
| --- | --- | --- | --- | --- |
| SF32LB52 | IN0–IN6 | Channel 7 | 1–8 | Scaled to PCLK1 |
| SF32LB57 | IN0–IN10 | Channel 11 | 1–12 | Fixed 48 MHz source |

## Single-ended GPADC measurements

Link [`//components/gpadc`](../components/gpadc/gpadc.h). Select the AVDD profile for the board.
Use `SF_GPADC_AVDD_1V8` on a 1.8 V AVDD design. Confirm external input availability for the
exact package and configure each analog pad in board or application code. HCLK can
[change](clock.md#what-the-drivers-do) between conversions and not during one.

```c
#include "components/gpadc/gpadc.h"

sf_err_t measure_inputs(uint16_t codes[3])
{
    const sf_gpadc_config_t config = {.supply = SF_GPADC_AVDD_DEFAULT};
    sf_gpadc_handle_t adc;
    sf_err_t err = sf_gpadc_open(&sf_gpadc1, &config, &adc);
    if (err != SF_OK) {
        return err;
    }

    const sf_gpadc_channel_t inputs[] = {SF_GPADC_IN2, SF_GPADC_VBAT, SF_GPADC_IN2};
    err = sf_gpadc_scan(adc, inputs, 3, codes);
    sf_err_t closed = sf_gpadc_close(adc);
    return err == SF_OK ? closed : err;
}
```

Each scan requests two 2 ms sleeps before its software trigger. The reference settles first,
then the converter core. Each slot samples the corresponding input in list order.
Repeated inputs occupy separate slots. For a single conversion use
`sf_gpadc_read(adc, SF_GPADC_VBAT, &code)`. Both calls return unsigned raw counts and
preserve the LDO reference trim and VBAT divider. Converting a code to a voltage
requires the applicable calibration and input divider. On the 3.3 V parts of SF32LB57 the VBAT
channel measures the separate `VBATS` pin and reads zero volts if the board leaves it open. A timeout resets the converter before
restoring its configuration. The handle can be reused. Stop all readers before closing it.

## Die temperature

Link [`//components/tsen`](../components/tsen/tsen.h) on SF32LB52. The single on-chip sensor has a
one-call interface. It returns the 12-bit code and a nominal die temperature using
`(raw + 3000) * 749 / 10100 - 277` degrees Celsius, rounded to the nearest millidegree.
The output unit expresses the numeric scale. Sensor calibration and thermal conditions
determine measurement accuracy.

```c
#include "components/tsen/tsen.h"

sf_err_t read_die_temperature(int32_t *out)
{
    sf_tsen_sample_t sample;
    sf_err_t err = sf_tsen_read(&sample);
    if (err == SF_OK) {
        *out = sample.millicelsius;
    }
    return err;
}
```

The driver selects a 1 or 2 MHz sensor clock using the live PCLK1 and a 6-bit divider.
A clock with no exact divisor returns `SF_ERR_NOT_SUPPORTED`. Only a fresh conversion
event qualifies the result.

SF32LB57 does not support the temperature sensor, and an image for it that links the driver
fails to build.

## Ownership and errors

Use the APIs in application task context. The drivers turn on the [module clock](clock.md#peripheral-clock-gates)
and the bandgap for a bounded conversion and turn them off again. The bandgap of SF32LB57 stays on,
because it also feeds the DLLs. The VBAT monitor is requested
only for scans containing `SF_GPADC_VBAT`. Keep unrelated software from changing these
controls during a conversion. GPADC and TSEN can be used in sequence while the ADC handle
stays open. Concurrent conversions return `SF_ERR_BUSY`. Missing completion returns `SF_ERR_TIMEOUT`. Only success updates outputs.

On SF32LB57, Bluetooth startup borrows GPADC to calibrate the radio. In an image that uses both,
list `gpadc1` under [`peripherals`](build-and-configuration.md#controllers-opened-in-c) and take
GPADC readings after the [controller has started](bluetooth.md#soc-rom-service-declaration).

Run `bazel test //tests/analog:analog_test` for register-level checks of both families,
including power-up timing, ordered scans, stale interrupts, timeout recovery and clock and bias restoration.
The model supplies digital result codes. On hardware, GPADC scans pass at 12 to 240 MHz on SF32LB52-LCD, SF32LB57-LCD and
Mosaico, and the die temperature on SF32LB52-LCD. Absolute accuracy is not measured.

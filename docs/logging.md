# Logging

`//components/log` provides thread-safe structured logging for Cortex-M33 firmware and host tests. Formatted records share a bounded static buffer. The [`console`](#uart-console) component sends them to a UART. An application can also choose another destination through link dependencies or a callback.

Use the log macros for the output of an application. They add a level and a tag, can be filtered at run time and removed at compile time, and keep the records of several tasks whole. [`printf`](#printf) is available for quick checks and for code that expects it.

---

## Bazel Targets

- [`//components/log:api`](../components/log/log.h) declares the logging interface. A caller that only writes raw text can use this header and link a provider of `sf_log_write()`.
- [`//components/log:log`](../components/log/log.c) provides filtering, per-tag overrides, bounded formatting, custom sinks and a weak fallback for `sf_log_write()`.
- [`//components/log:stdio`](../components/log/stdio.c) connects `stdout` and `stderr` to `sf_log_write()`. The `log` and `console` components and the runners link it.

---

## Severity Levels & Macros

Levels are ordered numerically from silent (`0`) to most verbose (`5`):

| Constant | Value | Output Prefix | Convenience Macro |
| --- | --- | --- | --- |
| `SF_LOG_NONE` | `0` | — | — |
| `SF_LOG_ERROR` | `1` | `E` | `SF_LOGE(tag, fmt, ...)` |
| `SF_LOG_WARN` | `2` | `W` | `SF_LOGW(tag, fmt, ...)` |
| `SF_LOG_INFO` | `3` | `I` | `SF_LOGI(tag, fmt, ...)` |
| `SF_LOG_DEBUG` | `4` | `D` | `SF_LOGD(tag, fmt, ...)` |
| `SF_LOG_VERBOSE` | `5` | `V` | `SF_LOGV(tag, fmt, ...)` |

Every emitted line follows the format:

```text
<LEVEL> (<tag>) <formatted message>\n
```

If `tag` is `NULL`, `-` is printed in its place. Trailing `\r` and `\n` characters in the message are normalized to a single `\n`.

### Compile-Time Stripping

Define `SF_LOG_MAX_LEVEL` (default: `SF_LOG_VERBOSE`) in compiler defines to strip macros above the chosen threshold completely at compile time so format strings and argument expressions generate zero code:

```c
// Example: keep ERROR, WARN, and INFO; compile out DEBUG and VERBOSE.
#define SF_LOG_MAX_LEVEL SF_LOG_INFO
```

At runtime, `SF_LOG*` macros check `sf_log_enabled(level, tag)` before evaluating format arguments.

---

## Runtime Filtering & Tag Overrides

The default global threshold starts at `SF_LOG_INFO`. Exact tag overrides take precedence over the global threshold (up to `SF_LOG_TAG_SLOTS = 8` concurrent overrides, each tag name up to `SF_LOG_TAG_MAX_LEN = 15` bytes excluding NUL):

```c
bool sf_log_set_level(sf_log_level_t level);
sf_log_level_t sf_log_get_level(void);

bool sf_log_set_tag_level(const char *tag, sf_log_level_t level);
bool sf_log_clear_tag_level(const char *tag);
bool sf_log_enabled(sf_log_level_t level, const char *tag);
```

When no tag overrides are installed, `sf_log_enabled()` checks an atomic counter and avoids acquiring the logger mutex entirely.

---

## UART Console

Add [`console`](../components/console/) to an image to send its logs, `printf` output and [fault records](runtime-and-memory.md#fault-records-componentsfault) to a UART. It is optional. Without a console or another sink, an image with `log` discards the output and otherwise runs unchanged.

```yaml
components:
  log: {}
  console:
    main: {}
```

The [`hello` example](../examples/hello/) uses this configuration. The board profile supplies the UART, so an empty instance is enough on SF32LB57-LCD, SF32LB52-LCD, Mosaico and Nano. With an exact part or a [project board](build-and-configuration.md#authoring-a-project-board) without `console` defaults, set `uart` and the pads yourself.

| Setting | Meaning |
| --- | --- |
| `uart` | Controller alias such as `uart1`. The console claims it, so no other component or [`peripherals`](build-and-configuration.md#controllers-opened-in-c) entry can use it. |
| `baud_rate` | 1200 to 6000000, 1000000 by default. The format is 8N1. Below 38400 baud a long record can take more than the 50 ms that other tasks wait, and their output is then dropped. |
| `tx`, `rx` | Pads such as `PA19` and `PA18`. Omit both to keep the pads as the boot ROM left them. `rx` is optional. |
| `enabled` | `false` removes the console and keeps its settings, for example in a [preset](build-and-configuration.md#project-presets). |

- **Opening**: The standard entry opens the console before it prepares memory, so static constructors and startup failures can print. If the UART cannot be opened, the application starts without output. An image with a custom entry calls `sf_console_open()` itself.
- **Line endings**: `\n` is sent as `\r\n`.
- **Input**: `sf_console_uart()` lends the open UART to the application, for example for `sf_uart_read()`. Do not close it.
- **Light sleep**: A write returns after the last bit is on the wire, so output is complete before the chip [sleeps](power.md). Input that arrives during sleep is lost.

### Serial monitor

`sdk.py monitor` shows the console until Ctrl-C. In a project it takes the baud rate and the function names from the last build in `build/` or the `-B` directory. Outside a project, or without a build, it opens the port at 1000000 baud.

```sh
sdk.py monitor --port "$PORT"
sdk.py monitor --port "$PORT" --reset --timestamps  # Restart the chip and time each line
sdk.py flash --port "$PORT" --monitor               # Build, program and watch the first start
```

The monitor puts a [fault record](runtime-and-memory.md#fault-records-componentsfault) into words. Lines of the monitor itself start with `---`.

```text
FAULT exc=00000003 pc=12020580 lr=12020631
 cfsr=00010000 hfsr=40000000 mmfar=e000ed34
 bfar=e000ed38 sp=20000ad8
--- HardFault: undefined instruction
--- pc in crash+0x4, lr in sf_app_main
```

- **Function names** are correct only if the board runs the last build. `lr` names the caller unless the function has already called another one.
- **Input**: Typed characters go to the board as they are, and Enter sends a single `\r`. The firmware has to echo them if you want to see them.
- **Restart**: `--reset` resets the chip over the debug link of USART1, which also works on boards without a reset line on the USB-UART, such as SF32LB52-LCD. If the link does not answer, it pulses RTS. Otherwise RTS and DTR stay released, because many boards wire them to the reset or a supply.
- **Reconnection**: If the USB device disappears, the monitor waits until it is back.
- **Redirection**: With the output in a file or a pipe, the monitor omits colors and prints its connection messages to `stderr`.

Close the monitor before `sdk.py flash` or `sdk.py run`, because all of them need the port.

> [!IMPORTANT]
> The programming tools reach the chip through USART1 at 1000000 baud. If the installed firmware uses another rate or other pads for USART1, `sdk.py flash` resets the board through RTS to connect. `sdk.py run --mode sram` and `sdk.py flash --app-only` do not work with such firmware. Keep the default rate on a development board.

---

## `printf`

`printf`, `puts` and `fprintf(stderr, ...)` work in every image with a console or a runner. An image with only `log` links them and discards the text. They use the full Picolibc formatter, including `%f` and `%lld`, which adds about 7 KiB of code.

- Output is unbuffered and appears at once, also without a newline. Every character is a separate write, so lines from several tasks can mix. Use the log macros or `sf_log_printf()` where that matters.
- Filters, compile-time stripping and [custom sinks](#custom-application-sink) do not apply.
- Call it from a task or the bare-metal main context, never from an ISR.
- `stdin` is not available. Read from `sf_console_uart()`.
- An image without `log`, a console or a runner fails to link with `undefined reference to 'stdout'`. Add one of them, or link `//components/log:stdio` with your [own `sf_log_write()`](#raw-text-output).

---

## Output Sinks & Thread Safety

### Raw text output

```c
void sf_log_write(const char *line);
```

The default formatter sends records to `sf_log_write()`. Its weak implementation discards the text. Choosing a board with the `text_log` capability permits features such as edge tracing, but selecting the board alone leaves the output channel unopened.

| Selection | Raw text destination |
| --- | --- |
| [`console`](#uart-console) in `product.yaml` | The configured UART, with `\r\n` line endings. |
| [`//components/boards/sf32lb57-lcd:runner` or `:blink_runner`](../components/boards/sf32lb57-lcd/runner_io.c) | The runner's USART1 handle via `sf_uart_write_string()`. Both adapters keep the console open through the exit marker. In an image that also has a `console`, the runner uses that UART, and `sdk.py run` needs it on `uart1` with the default rate and pads. |
| [`//components/boards/lab:runner`](../components/boards/lab/runner.c) | Arm semihosting via `SYS_WRITE0`. |

An application without a console or a runner can define its own `sf_log_write()` when it owns the output channel. Define it in a source file that is linked anyway, such as the one with `sf_app_main()`, or in a `cc_library` with `alwayslink = True`. In a separate file of an ordinary library, the linker can keep the empty default without a message. The standalone [SF32LB57-LCD console helper](../components/boards/sf32lb57-lcd/console.h) gives the caller a UART handle for explicit I/O. It leaves log routing to the application.

### Custom Application Sink

Install a custom callback to redirect, capture, or forward formatted records:

```c
typedef void (*sf_log_sink_t)(sf_log_level_t level, const char *tag, const char *line, void *user);
bool sf_log_set_sink(sf_log_sink_t sink, void *user);
```

- Pass `NULL` as `sink` to restore the `sf_log_write()` path. The callback receives only formatted records. Direct calls to `sf_log_write()`, including runner markers, bypass the callback.
- Both `tag` and `line` are borrowed only for the duration of the sink callback.
- Formatting uses a single static **192-byte** buffer (`SF_LOG_LINE_CAPACITY`, keeping task stacks small). Records exceeding 190 characters are truncated cleanly and terminated with `...\n`.
- No explicit initialization call is required: the internal `sf_mutex_t` initializes lazily using an atomic state machine on first use, with a 50 ms lock timeout.
- **Calling context**: Call from task or bare-metal main context only—never from an ISR, and never re-enter logging from inside a custom sink callback.

---

## Supported `printf` Format Subset

`sf_log_printf()` implements a minimal, deterministic, zero-heap formatter supporting the following conversions:

| Specifier | Argument Type | Notes |
| --- | --- | --- |
| `%%` | — | Literal `%` |
| `%s` | `const char *` | `NULL` formats as `(null)` |
| `%c` | `int` (as `char`) | NUL character (`\0`) formats as `?` |
| `%p` | `void *` | Prefixed lowercase hex (`0x...`) |
| `%d`, `%i` | `int` | Signed decimal; supports optional `0` zero-pad, width, and `l` (`long`) |
| `%u` | `unsigned` | Unsigned decimal; supports optional `0` zero-pad, width, `l` (`unsigned long`), and `z` (`size_t`) |
| `%x`, `%X` | `unsigned` | Lowercase / uppercase hex; supports optional `0` zero-pad, width, `l` (`unsigned long`), and `z` (`size_t`) |

### Unsupported Formats

- Floating-point specifiers (`%f`, `%g`, `%e`), `ll` 64-bit modifiers, `%zd`/`%zi`, left-alignment (`-`), precision (`.N`), alternate form (`#`), and widths exceeding the line buffer are not supported by `sf_log_printf()`.
- When an unsupported specifier is encountered, formatting stops immediately and appends `<format?>` so remaining varargs are never read with the wrong type.
- For full floating-point or advanced formatting, format into a caller buffer with Picolibc `snprintf()` and log the result with `%s`.

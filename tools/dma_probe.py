"""Fixed host traffic for the SF32LB57-LCD asynchronous UART DMA example."""

from .config import ConfigError


class UartDmaProbe:
    def __init__(self, uart):
        self.uart = uart
        self.pending = {
            "UART RX READY": bytes(range(64)),
            "UART RING READY": bytes(range(256)) * 2,  # Four 128-byte ring wraps.
        }

    def on_line(self, line):
        payload = self.pending.pop(line, None)
        if payload is not None:
            sent = self.uart.write(payload)
            if sent != len(payload):
                raise ConfigError(f"{line}: wrote {sent} of {len(payload)} bytes")
            self.uart.flush()

    def verify(self, lines):
        if self.pending:
            raise ConfigError(f"missing UART DMA prompt: {', '.join(self.pending)}")
        if "UART TX IRQ OK" not in lines:
            raise ConfigError("missing one-shot UART TX IRQ OK")
        # Stopping circular TX can truncate the last frame. Verify complete
        # lines in order across at least two full revolutions.
        cycle = [f"UART RING TX {n:02}" for n in range(1, 5)]
        frames = [line for line in lines if line.startswith("UART RING TX ")]
        if (
            frames
            and frames[-1] not in cycle
            and cycle[(len(frames) - 1) % 4].startswith(frames[-1])
        ):
            frames.pop()
        if len(frames) < 8 or any(line != cycle[i % 4] for i, line in enumerate(frames)):
            raise ConfigError("expected two complete ordered UART TX ring cycles")

"""Run the same checked MPS2-AN505 bundles as sdk.py run."""

from pathlib import Path

from tools.simulate import simulate

from ..errors import BackendError
from .base import Backend


class QemuSession:
    """The lab guest exits on completion. Keep its trace for the harness and reports."""

    platform = "lab"
    testbed_id = ""
    agent_revision = ""
    manual_reset = False
    dropped = 0

    def __init__(self, transcript):
        self.transcript = transcript
        self.console = self
        self.eof = False

    def read(self, timeout):
        if self.eof:
            return ""
        self.eof = True
        return self.transcript

    def write(self, data):
        raise BackendError("The lab guest only supports console output")

    def close(self):
        self.eof = True


class QemuBackend(Backend):
    name = "qemu"

    def open(
        self,
        instance,
        platform,
        build_dir=None,
        holder=None,
        will_confirm_boot=False,
        project_dir="",
    ):
        traces = simulate(
            Path(project_dir) / "product.yaml", Path(build_dir), echo=None, timeout=instance.timeout
        )
        return QemuSession("".join(line + "\n" for trace in traces.values() for line in trace))

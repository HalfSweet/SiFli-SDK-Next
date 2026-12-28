# SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
# SPDX-License-Identifier: Apache-2.0
"""Route lab products to QEMU and physical boards to the Lab Agent."""

from __future__ import annotations

from typing import List
from typing import Optional

from ..errors import BackendError
from .base import Backend
from .base import Session
from .board import BoardBackend
from .qemu import QemuBackend

#: Registry of backend name -> implementation.
BACKENDS = {
    BoardBackend.name: BoardBackend,
    QemuBackend.name: QemuBackend,
}

def select_backend_name(platform: str) -> str:
    """Pick the backend a platform implies.

    Only the *name* is decided here; installing a Lab Agent client is the
    caller's job, so a host platform never needs one to exist.
    """
    name = (platform or "").strip()
    if not name:
        raise BackendError(
            "Cannot choose a backend without a platform; pass --platform/--board."
        )

    if name == "lab":
        return QemuBackend.name
    return BoardBackend.name


def is_host_platform(platform: str) -> bool:
    """True when the platform runs on this machine rather than on a board."""
    return select_backend_name(platform) != BoardBackend.name


def create_backend(
    name: str,
    client: Optional[object] = None,
) -> Backend:
    """Instantiate a backend by name."""
    implementation = BACKENDS.get(name)
    if implementation is None:
        raise BackendError(
            f'Unknown backend "{name}"; known: {", ".join(sorted(BACKENDS))}'
        )
    if implementation.requires_lab_agent:
        if client is None:
            raise BackendError(
                f'Backend "{name}" needs a Lab Agent client, but none was supplied'
            )
        return implementation(client)
    return implementation()


def backend_names() -> List[str]:
    return sorted(BACKENDS)


__all__ = [
    "Backend",
    "BoardBackend",
    "QemuBackend",
    "Session",
    "BACKENDS",
    "backend_names",
    "create_backend",
    "is_host_platform",
    "select_backend_name",
]

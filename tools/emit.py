"""Repository rule protocol. Absolute input paths never enter the generated plan."""

import json
import sys
from pathlib import Path

from .config import ConfigError, Resolver

if __name__ == "__main__":
    try:
        contracts = {k: Path(v) for k, v in json.loads(sys.argv[2]).items()}
        preset = sys.argv[3] if len(sys.argv) > 3 else None
        target = sys.argv[4] if len(sys.argv) > 4 else None
        mode = sys.argv[5] if len(sys.argv) > 5 else None
        result = Resolver(contracts=contracts).resolve(
            Path(sys.argv[1]), preset=preset or None, target=target or None, mode=mode or None
        )
    except ConfigError as exc:
        sys.exit(str(exc))
    print(
        json.dumps({"plan": result.plan, "inputs": sorted(map(str, result.inputs))}, sort_keys=True)
    )

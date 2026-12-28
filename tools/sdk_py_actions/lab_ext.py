"""Lab Agent options shared by the SDK command and standalone service."""

from sdk_py_actions.cli import CommandRegistry

EXTENSION_ID = "lab_agent"
EXTENSION_VERSION = "1.0.0"
EXTENSION_API_VERSION = 2
MIN_SDK_VERSION = None

OPTIONS = [
    {
        "names": ["-c", "--config", "config_path"],
        "required": True,
        "help": "Runner configuration listing local testbeds.",
    },
    {"names": ["--host"], "help": "Override the listen address."},
    {"names": ["--port"], "type": int, "help": "Override the listen port."},
    {
        "names": ["--list", "list_only"],
        "is_flag": True,
        "help": "Print configured testbeds and exit.",
    },
    {"names": ["--check"], "is_flag": True, "help": "Validate the configuration and exit."},
    {"names": ["-v", "--verbose"], "is_flag": True, "help": "Log every request."},
]


def register(registry: CommandRegistry):
    registry.command(
        "lab-agent", start, help="Check, list or serve local lab testbeds.", options=OPTIONS
    )


def start(sdk_ctx, **kwargs):
    from lab_agent.runner import run

    return run(**kwargs)

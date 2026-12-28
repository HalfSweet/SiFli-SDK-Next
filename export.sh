#!/usr/bin/env bash
# Source this file from Bash or Zsh. Never terminate a caller on activation failure.
if [ -n "${BASH_VERSION-}" ]; then
    if [ "${BASH_SOURCE[0]}" = "$0" ]; then
        echo "Run 'source ./export.sh' to activate the SDK in your shell." >&2
        exit 1
    fi
elif [ -n "${ZSH_VERSION-}" ]; then
    case "${ZSH_EVAL_CONTEXT-}" in
        *:file) ;;
        *) echo "Run 'source ./export.sh' to activate the SDK in your shell." >&2; exit 1 ;;
    esac
else
    echo "Source export.sh from Bash or Zsh." >&2
    return 1
fi

_sifli_next_export() {
    local script root python settings entry
    if [ -n "${BASH_VERSION-}" ]; then
        script=${BASH_SOURCE[0]}
    else
        script=${(%):-%x}
    fi
    root=$(CDPATH= cd -- "$(dirname -- "$script")" && pwd -P) || return 1
    if ! command -v uv >/dev/null 2>&1; then
        echo "SiFli SDK requires uv on PATH. Install uv first." >&2
        return 1
    fi
    python=$(uv python find --no-project --system --offline "$(cat "$root/.python-version")") || {
        echo "Run '$root/install.sh' first." >&2
        return 1
    }
    settings=$("$python" -I "$root/tools/sdk_env.py" export "$@" --shell sh) || return 1
    [ -n "$settings" ] || return 0
    # Each line is a literal NAME=value. Do not evaluate shell code from paths.
    while IFS= read -r entry; do
        export "$entry" || return 1
    done <<SIFLI_NEXT_ENV
$settings
SIFLI_NEXT_ENV
    echo "SiFli SDK Next ($SIFLI_SDK_PROFILE) is active. Run sdk.py --help."
}

if _sifli_next_export "$@"; then
    unset -f _sifli_next_export
    return 0
else
    unset -f _sifli_next_export
    return 1
fi

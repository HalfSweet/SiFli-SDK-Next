#!/usr/bin/env bash
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
if ! command -v uv >/dev/null 2>&1; then
    echo "SiFli SDK requires uv on PATH. Install uv first." >&2
    exit 1
fi

# Apply bootstrap options before uv looks for the pinned Python interpreter.
enabled() {
    case "$1" in
        1|[Tt][Rr][Uu][Ee]|[Yy][Ee][Ss]|[Oo][Nn]) return 0 ;;
        *) return 1 ;;
    esac
}
if enabled "${SIFLI_SDK_MIRROR_CHINA:-}"; then
    export UV_PYTHON_DOWNLOADS_JSON_URL="${UV_PYTHON_DOWNLOADS_JSON_URL:-https://uv.agentsmirror.com/metadata/python-downloads.json}"
fi
if enabled "${SIFLI_SDK_OFFLINE:-}"; then
    export UV_OFFLINE=1
fi
for arg in "$@"; do
    case "$arg" in --offline|check|--check|--dry-run) export UV_OFFLINE=1 ;; esac
done

exec uv run --project "$root" --no-sync --isolated --python "$(cat "$root/.python-version")" \
    python -I "$root/tools/sdk_env.py" install "$@"

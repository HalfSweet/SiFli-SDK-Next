#!/usr/bin/env pwsh
# Forward the same arguments as install.sh without changing the caller's settings.
& {
    if (-not (Get-Command uv -CommandType Application -ErrorAction SilentlyContinue)) {
        throw 'SiFli SDK requires uv on PATH. Install uv first.'
    }
    $version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot '.python-version') -Raw).Trim()
    $manager = Join-Path $PSScriptRoot 'tools/sdk_env.py'
    $offline = $env:UV_OFFLINE
    $metadata = $env:UV_PYTHON_DOWNLOADS_JSON_URL
    $enabled = '1', 'true', 'yes', 'on'
    try {
        if ($env:SIFLI_SDK_MIRROR_CHINA -in $enabled -and -not $metadata) {
            $env:UV_PYTHON_DOWNLOADS_JSON_URL = 'https://uv.agentsmirror.com/metadata/python-downloads.json'
        }
        if ($env:SIFLI_SDK_OFFLINE -in $enabled -or $args -match '^(--offline|check|--check|--dry-run)$') {
            $env:UV_OFFLINE = '1'
        }
        & uv run --project $PSScriptRoot --no-sync --isolated --python $version python -I $manager install @args --shell powershell
        if ($LASTEXITCODE -ne 0) { throw 'SDK installation failed.' }
    } finally {
        $env:UV_OFFLINE = $offline
        $env:UV_PYTHON_DOWNLOADS_JSON_URL = $metadata
    }
} @args

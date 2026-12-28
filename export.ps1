#!/usr/bin/env pwsh
# Only publish settings after the complete profile has passed its offline check.
& {
    if (-not (Get-Command uv -CommandType Application -ErrorAction SilentlyContinue)) {
        throw 'SiFli SDK requires uv on PATH. Install uv first.'
    }
    $version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot '.python-version') -Raw).Trim()
    $python = & uv python find --no-project --system --offline $version
    if ($LASTEXITCODE -ne 0) { throw 'Run .\install.ps1 first.' }
    $manager = Join-Path $PSScriptRoot 'tools/sdk_env.py'
    $settings = & $python -I $manager export @args --shell powershell
    if ($LASTEXITCODE -ne 0) { throw 'SDK activation failed.' }
    if (-not $settings) { return }
    $values = $settings | ConvertFrom-Json -ErrorAction Stop
    foreach ($item in $values.PSObject.Properties) {
        [Environment]::SetEnvironmentVariable($item.Name, [string]$item.Value, 'Process')
    }
    function global:sdk.py {
        & $env:SIFLI_SDK_PYTHON (Join-Path $env:SIFLI_SDK_PATH 'sdk.py') @args
    }
    Write-Host "SiFli SDK Next ($env:SIFLI_SDK_PROFILE) is active. Run sdk.py --help."
} @args

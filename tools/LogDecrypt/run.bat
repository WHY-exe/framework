@echo off
setlocal

set "SCRIPT_DIR=%~dp0"

where uv >nul 2>nul
if errorlevel 1 (
    echo logcrypt: uv is required but was not found on PATH >&2
    echo Install it from https://docs.astral.sh/uv/getting-started/installation/
    exit /b 1
)

uv run --project "%SCRIPT_DIR%." --quiet logcrypt %*
exit /b %errorlevel%

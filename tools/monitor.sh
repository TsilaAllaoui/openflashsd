#!/usr/bin/env bash
set -euo pipefail

if [[ "${1:-}" == --help || "${1:-}" == -h ]]; then
    echo "Usage: $0 [PORT]   (default: PORT environment variable, then COM16)"
    exit 0
fi
exec "${ARDUINO_CLI:-arduino-cli}" monitor -p "${1:-${PORT:-COM16}}" --config baudrate=115200

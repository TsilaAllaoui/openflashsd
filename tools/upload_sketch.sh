#!/usr/bin/env bash
set -euo pipefail

# Preserve the original compile, upload and monitor shortcut.
TOOLS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$TOOLS/run_hw.sh" "$@"

#!/usr/bin/env bash
set -euo pipefail

TOOLS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export OPENFLASH_MOCK=0 OPENFLASH_LUA=1 OPENFLASH_DEBUG=1
exec "$TOOLS/build_gba.sh" --run "$@"

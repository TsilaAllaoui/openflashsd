#!/usr/bin/env bash
# Runs the flash drivers of the GBA on this computer, against virtual cartridges.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CART="${GBAVIRTUALCART:-$ROOT/../GBAVirtualCart}"
OUTPUT="$ROOT/gba/build/tests"

if [ ! -f "$CART/src/gbavc.cpp" ]
then
    echo "Error: GBAVirtualCart was not found in $CART" >&2
    echo "Set GBAVIRTUALCART=/path/to/GBAVirtualCart if needed." >&2
    exit 1
fi

mkdir -p "$OUTPUT"

# gba/tests/host comes first: its cart_bus.h replaces the real cartridge.
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra \
    -I"$ROOT/gba/tests/host" -I"$ROOT/gba/include" -I"$CART/include" \
    "$ROOT/gba/tests/test_m36_flash.cpp" \
    "$ROOT/gba/src/m36_flash.bn_iwram.cpp" \
    "$ROOT/gba/src/cart_content.bn_iwram.cpp" \
    "$CART/src/gbavc.cpp" \
    -o "$OUTPUT/test_m36_flash"

"$OUTPUT/test_m36_flash"

"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra \
    -I"$ROOT/gba/tests/host" -I"$ROOT/gba/include" -I"$ROOT/protocol" -I"$ROOT/protocol/tests" -I"$CART/include" \
    "$ROOT/gba/tests/test_s29_flash.cpp" \
    "$ROOT/gba/src/s29_flash.bn_iwram.cpp" \
    "$ROOT/gba/src/multi_cart.cpp" \
    "$ROOT/gba/src/cart_plan.cpp" \
    "$ROOT/gba/src/cart_content.bn_iwram.cpp" \
    "$ROOT/protocol/cart_layout.cpp" \
    "$CART/src/gbavc.cpp" \
    -o "$OUTPUT/test_s29_flash"

"$OUTPUT/test_s29_flash"

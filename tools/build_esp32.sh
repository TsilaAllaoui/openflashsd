#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CLI="${ARDUINO_CLI:-arduino-cli}"
PORT="${PORT:-COM16}"
JOBS="${JOBS:-$(nproc)}"
upload=0
monitor=0
multiboot=1
gba_args=()

while (( $# )); do
    case "$1" in
        --upload) upload=1 ;;
        --monitor) monitor=1 ;;
        --uart-only) multiboot=0 ;;
        --clean|--maps) gba_args+=("$1") ;;
        --port) PORT="${2:?--port requires a serial port}"; shift ;;
        -h|--help)
            cat <<'HELP'
Usage: tools/build_esp32.sh [options]
Build the GBA multiboot image and ESP32-C3 firmware. No upload by default.
  --upload       Flash after compiling
  --monitor      Open the USB serial monitor after success
  --port PORT    Override PORT (default COM16)
  --uart-only    Skip GBA build and start the UART server directly
  --clean        Clean the GBA multiboot build first
  --maps         Regenerate GBA maps before compiling
Set ARDUINO_CLI to a native CLI or the absolute WSL path to arduino-cli.exe.
tools/run_hw.sh and tools/upload_sketch.sh include --upload --monitor.
HELP
            exit 0 ;;
        *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done

if ! command -v "$CLI" >/dev/null; then
    echo "Cannot find Arduino CLI: $CLI. Set ARDUINO_CLI to its path." >&2
    exit 1
fi

sketch="$ROOT/esp32/openflash_esp32"
library="$ROOT/protocol"
gbasave="$ROOT/esp32/build/libgbasave"
output="$ROOT/esp32/build/uart"
python3 "$ROOT/tools/prepare_libgbasave.py"
if (( multiboot )); then
    "$ROOT/tools/build_gba.sh" --multiboot "${gba_args[@]}"
    python3 "$ROOT/tools/prepare_multiboot.py"
    sketch="$ROOT/esp32/build/multiboot/openflash_esp32"
    output="$ROOT/esp32/build/multiboot/bin"
fi
mkdir -p "$output"
echo "Building ESP32-C3 firmware in $output"
if [[ "$CLI" == *.exe ]]; then
    CLI="$(command -v "$CLI")"
    sketch="$(wslpath -w "$sketch")"
    library="$(wslpath -w "$library")"
    gbasave="$(wslpath -w "$gbasave")"
    output="$(wslpath -w "$output")"
    cd /mnt/c
fi

args=(compile --fqbn esp32:esp32:esp32c3 --board-options CDCOnBoot=cdc
      --library "$library" --library "$gbasave" --jobs "$JOBS" --output-dir "$output")
if (( upload )); then
    echo "Upload port: $PORT"
    args+=(--upload --port "$PORT")
fi
"$CLI" "${args[@]}" "$sketch"
if (( monitor )); then
    ARDUINO_CLI="$CLI" exec "$ROOT/tools/monitor.sh" "$PORT"
fi

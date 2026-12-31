# OpenFlashSD on ESP32-C3

Run commands from the repository root. Use `./tools/run_hw.sh` to bundle the GBA image,
upload and monitor. A direct Arduino sketch build starts in UART-only mode and needs both
libraries below.

| Part | Role |
| --- | --- |
| [`protocol` library](../protocol/library.properties) | Packets, fast link settings and the format of multi-game cartridges, shared with the GBA |
| `libgbasave` library | Save patches. [prepare_libgbasave.py](../tools/prepare_libgbasave.py) copies the needed files from the [submodule](../BUILDING.md#libgbasave) in `esp32/lib/libgbasave` to `esp32/build/libgbasave` |
| `Serial` | Log over USB, and [commands for multi-game cartridges](../MULTICART.md#terminal-commands) |
| `Serial1` | Packets from and to the GBA |

The sketch sets a 24 KiB loop stack, because libgbasave needs about 10 KiB of it.

- [Build the firmware, check GPIO assignments and prepare the SD card](../BUILDING.md#esp32-c3-and-sd-card)
- [Run native protocol tests without a board](../BUILDING.md#run-the-native-protocol-tests)
- [Test with the Python sender or a GBA](../BUILDING.md#test-the-hardware)
- [How flashing and save patches work](../FLASHING.md#how-it-works)
- [How multi-game cartridges work](../MULTICART.md#how-it-works)

# OpenFlashSD on ESP32-C3

Run commands from the repository root. The sketch uses the shared
[`protocol` library](../protocol/library.properties), USB CDC for logs and
`Serial1` for GBA packets.

Use `./tools/run_hw.sh` to bundle the GBA image, upload and monitor.
A direct Arduino sketch build starts in UART-only mode.

- [Build the firmware, check GPIO assignments and prepare the SD card](../BUILDING.md#esp32-c3-and-sd-card)
- [Run native protocol tests without a board](../BUILDING.md#run-the-native-protocol-tests)
- [Test with the Python sender or a GBA](../BUILDING.md#test-the-hardware)

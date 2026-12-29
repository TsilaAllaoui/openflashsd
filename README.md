# OpenFlashSD

[Build, run, debug and test OpenFlashSD](BUILDING.md) covers mGBA with Lua,
GDB, multiboot, the ESP32-C3 firmware and SD card, and serial testing.

- Run the virtual SD browser with `./tools/run_virtual.sh`.
- Build both sides without flashing with `./tools/build_esp32.sh`.
- [Set up the cable and SD card](BUILDING.md#check-the-connections), then use
  `./tools/run_hw.sh --port COM16` and hold **Start + Select** at GBA power-on.

The GBA can browse the ESP32's SD card, show the details of a selected ROM
and send debug messages. The ESP32
also handles PING and returns sample cart information. The GBA can also dump
the inserted cartridge and [back up its save](BUILDING.md#back-up-a-cartridge)
to the SD card. Use the GBA mock build to try the flash and restore screens,
which still need hardware integration.

## GBA screens

![main_menu](images/main_menu.bmp)
![file_browser](images/file_browser.bmp)
![process](images/process.bmp)
![restore_save_process](images/restore_save_process.bmp)
![dump_infos](images/dump_infos.bmp)
![backup_save_process](images/backup_save_process.bmp)
![rom_infos](images/rom_infos.bmp)
![save_process](images/save_process.bmp)

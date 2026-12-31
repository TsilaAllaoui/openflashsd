# OpenFlashSD

OpenFlashSD turns an ESP32-C3 with an SD card into a cartridge tool for the Game Boy
Advance. The GBA starts it over the link cable, without a PC. The GBA reads and writes the
cartridge, the ESP32 reads and writes the SD card.

## Features

| Feature | Status |
| --- | --- |
| Start on the GBA by multiboot | Works |
| Browse the SD card and show ROM details | Works |
| [Back up a ROM or a save](BUILDING.md#back-up-a-cartridge) to `/dump/roms` and `/dump/saves` | Works, about 115 KiB/s |
| [Flash a ROM](FLASHING.md) to a cartridge with the M36L0T7050 chip | Works, about 40 KiB/s |
| [Patch a game](FLASHING.md#saves) to save inside the flash chip | Tested on a virtual cartridge only |
| [Multi-game cartridges](MULTICART.md) with the S29GL01GS chip and the GBABR menu: add and erase games, back up and restore saves, the game list or everything | Adding games and restoring the list work. The [Cart Tools](MULTICART.md#cart-tools) screens (**L** or **R** in the main menu) open on a GBA. Erasing is tested on a virtual cartridge only |
| Restore a save on other cartridges | Not available, only its screens in the GBA mock build |

## Documentation

| Page | Content |
| --- | --- |
| [Build, run and test](BUILDING.md) | Tools, mGBA with Lua, GDB, multiboot, wiring, SD card, backups, tests |
| [Flash a cartridge](FLASHING.md) | Supported chips, steps, saves, messages, how it works, adding a chip |
| [Multi-game cartridges](MULTICART.md) | S29GL01GS with the GBABR menu, Cart Tools screens, terminal commands, recovery after errors |
| [ESP32-C3 firmware](esp32/README.md) | Libraries and entry points of the sketch |
| [Packet format](protocol/common.h), [fast link](protocol/fast_link.h) | Protocol between both sides |

## Quick start

```bash
git submodule update --init --recursive

# Virtual SD card in mGBA, no hardware needed
./tools/run_virtual.sh

# Build both sides without uploading
./tools/build_esp32.sh

# Upload to the ESP32-C3 and open its log
./tools/run_hw.sh --port COM16
```

[Set up the cable and SD card](BUILDING.md#check-the-connections) before the last command,
then hold **Start + Select** while switching on the GBA.

## GBA screens

![main_menu](images/main_menu.bmp)
![file_browser](images/file_browser.bmp)
![process](images/process.bmp)
![restore_save_process](images/restore_save_process.bmp)
![dump_infos](images/dump_infos.bmp)
![backup_save_process](images/backup_save_process.bmp)
![rom_infos](images/rom_infos.bmp)
![save_process](images/save_process.bmp)

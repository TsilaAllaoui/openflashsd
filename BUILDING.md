# Build, run and test OpenFlashSD

Run these commands in **Bash from the repository root** on Linux or WSL. Use
[tools/build_gba.sh](tools/build_gba.sh) for the GBA. `gba/build.sh` expects another
working directory and does not set up Lua.

## Command reference

| Goal | Command |
| --- | --- |
| Run the GBA in mGBA with Lua | `./tools/run_virtual.sh` |
| Build UI mocks only | `./tools/build_gba.sh` |
| Build the GBA for physical multiboot | `./tools/build_gba.sh --multiboot` |
| Build both sides without flashing | `./tools/build_esp32.sh` |
| Build both and upload without opening a monitor | `./tools/build_esp32.sh --upload` |
| Build, flash the ESP32-C3 and monitor for a GBA | `./tools/run_hw.sh --port COM16` |
| Open the USB monitor and [terminal](MULTICART.md#terminal-commands) | `./tools/monitor.sh COM16` |
| Run native tests | `./tools/build_esp32_tests.sh` |
| Test the flash drivers on virtual cartridges | `bash ./tools/build_gba_tests.sh` |

The hardware workflow embeds the GBA program in ESP32 flash. Once flashed,
the ESP32 can boot the GBA without a PC. See [physical setup](#gba-and-esp32-together)
for the cable, SD card and power-on sequence.

## Quick start without hardware

With the [GBA tools](#gba-setup) installed, run mGBA with the Lua server.

```bash
git submodule update --init --recursive
./tools/run_virtual.sh
```

Press **Start** for a debug message, then **A** on **Flash Cart** to browse
the simulated SD card. Open **gba/** to test a multi-packet response.
No ESP32, physical SD card or separate Lua process is needed.

| Goal | Where to start |
| --- | --- |
| Exercise menus, confirmations and simulated progress | [GBA UI mocks](#gba-build-modes) |
| Test GBA packets and browse a virtual SD card | [mGBA and Lua](#test-the-lua-server) |
| Step through GBA C++ | [GDB and VS Code](#debug-the-gba) |
| Test the ESP32 protocol on the host | [Native tests](#run-the-native-protocol-tests) |
| Build a RAM-bootable GBA image | [Multiboot](#build-for-multiboot) |
| Read a physical SD card | [ESP32-C3 setup](#esp32-c3-and-sd-card) and [hardware checks](#test-the-hardware) |

**Current scope.** The GBA browses the SD card, shows ROM details, backs up cartridges and
[flashes games](FLASHING.md). It reads and writes the cartridge itself, because the ESP32 has
no connection to the cartridge slot. Save restore works on [multi-game cartridges](MULTICART.md)
only and is simulated in the UI mocks. Save types of `.gba` files on the SD card show as `UNKNOWN`.

## GBA setup

Install GNU Make, Python 3, [devkitPro's GBA development tools](https://devkitpro.org/wiki/Getting_Started)
(`gba-dev`, including devkitARM, grit and gbafix) and mGBA Qt with Lua scripting
and GDB support. Initialize the pinned Butano submodule as shown above.
For a default devkitPro installation, set the paths and check the tools.

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITARM="$DEVKITPRO/devkitARM"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
command -v arm-none-eabi-g++ arm-none-eabi-nm grit gbafix
mgba-qt -h | grep -E -- '--script|--gdb'
```

If mGBA lacks `--script`, use a scripting-enabled build. The build script
accepts `MGBA=/path/to/mgba-qt`, `NM=/path/to/arm-none-eabi-nm` and `JOBS=4`
as environment overrides. The Lua workflow was tested with mGBA Qt
`0.11-9146-c3c8e5e81` and devkitARM GCC 16.1.0.

## GBA build modes

The script cleans automatically when you change mock, debug or Lua flags.
Use `--clean` to force a rebuild, especially after running Make directly.
Multiboot uses `gba/build_mb/` separately from `gba/build/`, so switching
between the two launchers preserves the other build. Omit `--run` to build only.

```bash
# Default UI simulation using gba/src/mock/mocks.cpp
./tools/build_gba.sh --clean --run

# GBA packet encoder and decoder with the Lua server in mGBA
OPENFLASH_MOCK=0 OPENFLASH_LUA=1 OPENFLASH_DEBUG=1 ./tools/build_gba.sh --clean --run

# Cartridge ROM with real link-port UART
OPENFLASH_MOCK=0 OPENFLASH_LUA=0 OPENFLASH_DEBUG=0 ./tools/build_gba.sh --clean
```

Each produces `gba/gba.gba` and its matching symbol file `gba/gba.elf`.
The defaults are mock on, Lua off and debug off. **Set mock to 0 for Lua**
or the filesystem API will serve built-in data without sending LIST_FILES.
Debug enables `-Og`, symbols, Butano assertions and logging. The **Start**
packet works independently of that flag.

After editing Tiled files, add `--maps` to your build command. This runs
`python3 tools/tmx_to_cpp.py maps` inside `gba/` and rewrites tracked files in
`gba/include/generated/` and `gba/src/generated/`. Normal builds already have
the generated maps. All maps share the pictures and the palette of `gba/graphics/tiles.bmp`. The two
pages of the main menu are `main_menu_bg.tmx` and `cart_tools_bg.tmx` in `gba/maps/`.

The mock build always shows the [Cart Tools](MULTICART.md#cart-tools) page, with made-up games. The Lua
build never does, because there OpenFlash itself is the cartridge.

## Test the Lua server

The build script finds `openflash::gba::mailbox` in the ELF using `nm`, inserts
its address into [uart_template.lua](gba/lua/uart_template.lua) and writes
`gba/build/uart_runtime.lua`. The script runs inside mGBA and exchanges bytes
with the GBA through two RAM buffers each frame. It supplies its own
`MOCK_FILES` table. Edit the template and rebuild to change the test data.

To rerun the last Lua build without recompiling, use the matching pair.

```bash
mgba-qt -2 --script gba/build/uart_runtime.lua gba/gba.gba
```

1. Check **Tools → Scripting** for `[OpenFlash] Virtual ESP32 mock server started`
   and the mailbox address. Press the emulated **Start** button and look for `GBA DEBUG:`.
2. Press **A** on the leftmost menu item. Expect `LIST_FILES path=/` and a
   browser containing folders such as `SAVESTATE/`, `ROMHACK/` and `gba/`.
   The ROM browser filters out unrelated files.
3. Use **Up/Down** to move, **Left/Right** to jump eight entries, **A** to
   enter a folder and **B** to go up or return to the menu.
4. Open `/ROMHACK` for a nine-entry listing. Open `/gba` for 123 entries
   split across two replies. Look for `NOT_FINISHED_YET` followed by `OK`.
   Seeing `1-8/100` is expected. The [client](gba/include/constants.h) keeps
   at most 100 matching entries and limits paths to 128 bytes.
5. **F6** on the keyboard injects a PING from Lua into the GBA receive buffer.
   The current GBA client only consumes listing replies. Use **Start** and
   directory navigation to verify communication in both directions.

Backups are real files in `gba/virtual_sd/dump/roms` and `gba/virtual_sd/dump/saves`. The
emulated cartridge is OpenFlash itself, so a dump can be compared with the ROM:

```bash
cmp -n "$(stat -c%s gba/gba.gba)" gba/gba.gba "gba/virtual_sd/dump/roms/ROM TITLE_SBTP.gba" && echo identical
```

If **Loading files...** stays up, close mGBA and repeat the clean Lua build.
Check that the generated script loaded and that its logged address matches
`arm-none-eabi-nm -C gba/gba.elf | grep 'openflash::gba::mailbox'`.
A missing symbol usually means an old build or Lua disabled. A missing
`butano.mak` means the submodule needs initialization.

## Debug the GBA

Open the repo root in VS Code with the Microsoft C/C++ extension. The
[VS Code tasks](.vscode/tasks.json) build the Lua version and start mGBA.
Set a breakpoint in
`gba/src/api/filesystem_api.cpp` at `request_files`, choose
**GBA: Debug + Lua + GDB** and press **F5**. Continue execution and press
**A** on Flash Cart. The default **GBA: Build** task uses UI mocks.

The [launch configuration](.vscode/launch.json) uses
`/opt/devkitpro/devkitARM/bin/arm-none-eabi-gdb` and connects to
`127.0.0.1:2345`. Check `/tmp/openflash-mgba-gdb.log` on startup failure.
Close the previous mGBA window before restarting the task.

For a manual session, start mGBA in one terminal.

```bash
OPENFLASH_MOCK=0 OPENFLASH_LUA=1 OPENFLASH_DEBUG=1 ./tools/build_gba.sh --clean
mgba-qt -2 -g --script gba/build/uart_runtime.lua gba/gba.gba
```

In a second terminal, connect and stop at `main`.

```bash
arm-none-eabi-gdb gba/gba.elf -ex 'target remote 127.0.0.1:2345' -ex 'break main' -ex continue
```

Type `continue` to run. If GDB reports `Can't detach process` on exit,
close the emulator before the next session.

## Run the native protocol tests

Run `./tools/build_esp32_tests.sh` with CMake 3.20 or newer, a C++17 compiler and
the [libgbasave submodule](#libgbasave). Expect three passing CTest targets. The [host logging stub](esp32/tests/host/Arduino.h)
is confined to CMake. Firmware builds still use the real Arduino core.

- `openflash_protocol` checks packet parsing, recovery, ping, file listing,
  backup uploads, file downloads and save patches.
- `multiboot` simulates a GBA and checks the handshake, header, transfer
  offsets, minimum and maximum image sizes, checksum and failure handling.
- `cart` checks backups, new games and restoring for [multi-game cartridges](MULTICART.md#tests).

For detailed output run `ctest --test-dir esp32/build -V`.

## Build for multiboot

```bash
./tools/build_gba.sh --multiboot
arm-none-eabi-readelf -h gba/gba_mb.elf | grep 'Entry point'
```

Expect `gba/gba_mb.gba` and a RAM entry point of `0x2000000`.
The script selects Butano's [multiboot linker rule](gba/lib/butano/butano/butano_dka.mak)
and disables mocks, Lua and debug. Adding `--run` checks menu startup in mGBA.
Directory browsing in this build requires a hardware peer.

`./tools/build_esp32.sh` runs that GBA build automatically.
[prepare_multiboot.py](tools/prepare_multiboot.py) checks the header and size,
pads to a 16-byte boundary and generates a flash-resident array in a copy of
the sketch under `esp32/build/multiboot/`. The firmware binaries are in
`esp32/build/multiboot/bin/`. Run `./tools/run_hw.sh` after changing either
side to update the board. The SD card only needs the files you want to browse.

Compiling the source sketch directly or using `--uart-only` skips multiboot.
Use this for a separately launched GBA program or the Python serial tester.

## ESP32-C3 and SD card

### Check the connections

These are the **GPIO assignments in the firmware**. Verify the soldered cable
against them. The repo has no cable colour chart or board power schematic.

| Signal | ESP32-C3 GPIO | Use |
| --- | --- | --- |
| GBA SO (pin 2) | 5 | Multiboot data in, then ESP32 UART RX |
| GBA SI (pin 3) | 6 | Multiboot data out, then ESP32 UART TX |
| GBA SC (pin 5) | 7 | **Required** clock during multiboot, released for UART |
| GBA SD (pin 4) | 4 | Optional input with pull-down during multiboot |
| GBA ground (pin 6) | GND | Common ground |
| SD card SCK / MISO / MOSI / CS | 0 / 1 / 3 / 10 | [SPI card driver](esp32/openflash_esp32/src/drivers/sd_filesystem.cpp) |

Check continuity to the console end of your cable. A cable with only UART
RX, TX and ground needs the SC wire added for boot. Compare the
[pin definitions](esp32/openflash_esp32/src/constants.h) and
[normal-mode wiring example](https://github.com/akkera102/gba_01_multiboot).
After boot the GBA link uses **115200 baud, 8N1**, except for [backup data](#back-up-a-cartridge). USB CDC
(`Serial`) carries debug text and the [terminal commands](MULTICART.md#terminal-commands) at 115200. Binary requests go to `Serial1`.
The link cable's signal named SD is separate from the SPI card reader.

Start with a readable card containing a folder such as `/gba` and a small
homebrew file with a lowercase `.gba` extension. The driver checks `.gba`
and `.sav` case-sensitively. File sizes come from the same directory read as the names.

The optional `/openflash.cfg` goes at the card root. Defaults are a 4096-byte
packet payload and 8 MHz SPI. [esp32/openflash.cfg.example](esp32/openflash.cfg.example)
sets 1024 bytes and 20 MHz. The [sketch example](esp32/openflash_esp32/openflash.cfg.example)
sets 4096 bytes and 40 MHz. Start without the file to isolate mount problems.
The driver mounts at 8 MHz first and retries at 8 MHz if the configured speed
fails. If you see `Failed to initialize SD card`, setup stops before processing
requests. Check the card and SPI pins, then reset the board.

### libgbasave

The firmware uses [libgbasave](https://github.com/TsilaAllaoui/libgbasave) to
[patch games](FLASHING.md#saves). It is a submodule in `esp32/lib/libgbasave`:

```bash
git submodule update --init --recursive
```

libgbasave is not an Arduino library. [prepare_libgbasave.py](tools/prepare_libgbasave.py)
therefore copies the files for small devices to `esp32/build/libgbasave` in the layout that the
Arduino CLI expects. The build scripts run it automatically.

### Compile and upload from WSL

The scripts can use a **Windows** Arduino CLI executable from Bash. Set
`ARDUINO_CLI` to its absolute WSL path if it isn't already exported. Keep the
quotes around it. Tested versions are Arduino CLI 1.5.1 and
`esp32:esp32@3.3.11`. Use the same CLI to install the Espressif board package
and to build. A Linux CLI pointed at Windows Arduino15 tools can fail with
`esptool: No such file or directory`.

```bash
# If needed, set this to the actual executable first
# export ARDUINO_CLI="/mnt/c/path/to/arduino-cli.exe"
"$ARDUINO_CLI" version
"$ARDUINO_CLI" core list
"$ARDUINO_CLI" board list
```

If the ESP32 core is missing, install it with that CLI.

```bash
index=https://espressif.github.io/arduino-esp32/package_esp32_index.json
"$ARDUINO_CLI" core update-index --additional-urls "$index"
"$ARDUINO_CLI" core install esp32:esp32@3.3.11 --additional-urls "$index"
```

The scripts call `wslpath` for a Windows CLI ending in `.exe`. For native
Linux, use a native board package, set `ARDUINO_CLI=arduino-cli` and use a
port such as `/dev/ttyACM0`. Close any other program holding the selected
port before upload. The scripts leave unrelated processes running.

```bash
# Optional build check. This does not touch the board.
./tools/build_esp32.sh

# Flash and open the monitor. Substitute your USB CDC port.
./tools/run_hw.sh --port COM16
```

`PORT` defaults to `COM16`. Pass `--port` or set `PORT` to override it.
`./tools/upload_sketch.sh` remains an alias for `./tools/run_hw.sh`.
Both forward `--clean`, `--maps` and `--uart-only`. The monitor opens only
after successful compilation and upload. Use `./tools/build_esp32.sh --help`
for the complete list of options.

For editor support, `ARDUINO_CLI=arduino-cli ./tools/generate_config.sh`
writes `esp32/intellisense-build/compile_commands.json` only. The VS Code
**C/C++: Select IntelliSense Configuration** command switches between
**OpenFlash GBA** and **OpenFlash ESP32**. Check the machine-specific paths
in [.vscode/c_cpp_properties.json](.vscode/c_cpp_properties.json).

## Test the hardware

### ESP32 and SD card without a GBA

Flash with `./tools/run_hw.sh --uart-only` to bypass the multiboot wait.
Run `./tools/run_hw.sh` again to restore automatic GBA boot after testing.

Use a 3.3 V USB-to-UART adapter in place of the GBA. Disconnect the GBA
first. Connect adapter TX to GPIO 5, RX to GPIO 6 and ground to ground.
Use the **adapter port** for [sender.py](esp32/tools/sender.py). Keep the
board's USB CDC port open separately for firmware logs. Run Python on the
system that owns the adapter port.

```bash
python3 -m venv .venv
.venv/bin/python -m pip install pyserial
.venv/bin/python esp32/tools/sender.py --port /dev/ttyUSB0 --baud 115200 --verbose
```

For Windows Python, use `py -m pip install pyserial` and
`py esp32/tools/sender.py --port COM21 --verbose`, replacing COM21 with the
adapter's port. At the sender prompt, try these one at a time.

| Input | Expected result |
| --- | --- |
| `/ping` | `PING RESPONSE` with status `OK` |
| `/ls` | Root entries, packet count and timings |
| `/ls /gba` | Contents of that folder, or `NOT_FOUND` if absent |
| `/clear` | Clear the serial receive buffer |
| `/quit` | Close the port |

### GBA and ESP32 together

1. With power off, disconnect any USB-to-UART test adapter, check the
   [wiring](#check-the-connections), insert a readable SD card in the ESP32
   and attach the link cable. Leave the GBA off.
2. Connect the ESP32 over USB. Run `./tools/run_hw.sh --port COM16` for
   the first flash or after code changes. Once flashed, reset the ESP32
   and use `./tools/monitor.sh` if you want logs. A mounted SD card is
   required before the loader starts.
3. Wait for `Multiboot: Waiting for GBA`. Hold **Start + Select** while
   switching on the GBA, then release once the boot logo waits for the
   transfer. Without a cartridge the BIOS enters multiboot automatically.
   The [GBA BIOS](https://rust-console.github.io/gbatek-gbaonly/#bios-multi-boot-single-game-pak)
   handles the buttons. The ESP32 polls the link for a receiver.
4. After the [transfer](esp32/openflash_esp32/src/multiboot.cpp), look for
   `Multiboot: CRC OK`, `OpenFlash UART ready at 115200` and the GBA menu.
   The [link driver](esp32/openflash_esp32/src/drivers/gba_link.cpp) releases
   the clock and the sketch switches the two data pins to `Serial1`.
5. Press **Start** for `GBA DEBUG:`. Press **A** on **Flash Cart** to list
   the card. Check for `Requested path: /` and `Response sent to GBA:`.
   Seeing the card's folders on the GBA confirms the return path.
6. For another boot, turn the GBA off and reset the ESP32 to re-enter the
   wait loop. After a successful transfer it stays in UART mode until reset.

| Symptom | Check |
| --- | --- |
| No wait message | Check the SD mount, USB port and that the firmware includes multiboot. Reset with the monitor open. |
| Repeated waiting, especially `FFFF` or `0000` | Check SC on GPIO 7, SO on GPIO 5, SI on GPIO 6, shared ground and the BIOS boot screen. |
| Header, offset or CRC error | Note the exchange number and reply. The ESP32 retries. Restart the GBA with Start + Select if the BIOS has left receive mode. |
| Start logs, browser waits | Check SD listing logs and the GPIO 6 → GBA SI connection. |
| `Can't read folder` | The GBA asked three times without a complete answer. Check the same logs and the cable. |
| `Some files not shown` | The folder has more than 100 entries, a path is longer than 128 bytes, or part of the list was lost three times. Compare with `Files count:` in the ESP32 log. |

### Back up a cartridge

Choose the dump screen or **Save process > Backup** in the menu. The first look at a cartridge can take
several seconds, because the GBA searches the whole ROM for its save type.

- ROMs go to `/dump/roms/NAME_CODE.gba` and saves to `/dump/saves/NAME_CODE.sav`.
  The folders are created when needed. Existing files are kept and the new one gets
  `_2`, `_3` and so on.
- The ESP32 log shows `Backup saved:` with the path. If the backup made just before
  has disappeared from the card, it also shows `WARNING, the previous backup is gone:`.
- Data goes over the fast link: the GBA's synchronous 32-bit mode, clocked by the
  ESP32 on SC. The progress screen shows the real speed, see [Speed](#speed).
- Each 16 KiB block has a CRC32 and is sent again when damaged. After three damaged
  blocks in a row, or when about one in five is damaged, the clock drops from 2 MHz to
  1.5 MHz, 1 MHz, 500 kHz and 250 kHz, then the UART takes over at about 10 KB/s. The ESP32 log shows `Fast link: damaged block`.
  A shorter cable helps when that happens often.
- **B** stops a backup. The ESP32 then deletes the unfinished `.part` file.
- Dump a ROM twice and compare the two files before relying on it.

| Limit | Result |
| --- | --- |
| [Multi-game cartridge](MULTICART.md) | Only the game that was played last, or its save. **L**, **Backup Cart**, **Full cart** copies everything |
| 128 KiB flash game patched to use SRAM | **Patched save, no backup** |
| EEPROM game patched to use SRAM | The ROM still names EEPROM, so the backup can be wrong |
| Game that [saves in the flash chip](FLASHING.md#saves) | The save backup reads the RAM, not the save areas in the chip. A dump of the ROM contains them, but not as a `.sav` file |
| Flashable cartridge with a chip larger than its game | The dump has the size of the chip, for example 16 MiB for a 4 MiB game, because old data after the game cannot be told apart from it |

### Speed

The GBA's link port supports 2 MHz at most, which is 250 KB/s without any pause. That
limit cannot be raised from the ESP32. What one 16 KiB block of a dump costs, by
calculation:

| Part | Time |
| --- | --- |
| Data at 2 MHz, with 3 us between words for the GBA | About 90 ms |
| Changing between UART and fast link | 2 ms |
| Request and reply over the UART | 3 ms |
| Writing to the SD card | Depends on the card and its clock |

**Measured on hardware:** about 115 KiB/s, with peaks of 121 KiB/s.

What matters for the speed:

- **`max_payload_size`** has no effect on this speed. It limits UART packets only, and file
  blocks do not use them.
- **SD clock:** without `/openflash.cfg` the card runs at 8 MHz. Try
  `max_sd_frequency=20000000`, see [the example](esp32/openflash.cfg.example).
- **Cable:** keep it short. `damaged block` lines in the log mean it is too long for the
  current clock.

## Verification

| Part | Real hardware | Computer |
| --- | --- | --- |
| Multiboot, SD browsing, backups | Works | Native tests, mGBA for browsing and backups |
| Flashing an M36L0T7050 cartridge | Works | [Virtual cartridge](FLASHING.md#tests) |
| Save patches | Not tested yet | Native tests and virtual cartridge |
| Multi-game S29GL01GS cartridges | Adding a game and restoring the game list work. The Cart Tools screens open. Erasing a game is not confirmed yet | [Virtual cartridge](MULTICART.md#tests) with the content of a real one |
| Save restore on other cartridges | Not available | Mock screens only |

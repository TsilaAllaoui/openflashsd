# Flash a cartridge

OpenFlashSD writes a `.gba` file from the SD card to a flashable cartridge and patches the game
to save on it. This page is about cartridges for one game, where the save goes into the flash
chip itself. Cartridges with a menu are described in [Multi-game cartridges](MULTICART.md).

| Supported chip | ID | Size | Erase blocks | Saves |
| --- | --- | --- | --- | --- |
| ST M36L0T7050 | `0020`/`88C4` | 16 MiB | 127 of 128 KiB, then 4 of 32 KiB | In the flash chip |
| Spansion S29GL01GS | `0001`/`227E`/`2228`/`2201` | 128 MiB | 1024 of 128 KiB | In the FRAM, see [Multi-game cartridges](MULTICART.md) |

Every other cartridge is refused before anything is erased. [Add a chip](#add-a-chip)
explains how to support another one.

**Status:** flashing works on a real M36L0T7050 cartridge. Save patching passes all tests on
a virtual cartridge and has not run on a real one yet.

## Steps

**Flashing an M36L0T7050 replaces the game.** [Back up](BUILDING.md#back-up-a-cartridge) the cartridge
first, use fresh batteries, and leave the cartridge in while it runs.

1. Start the GBA by multiboot with the cartridge inserted.
2. Choose **Flash Cart** and select a `.gba` file.
3. On **ROM Information**, press **A** and confirm.
4. Wait for **Flash complete!**. For some games it also shows how to save. There is no cancel button on
   purpose.

If it stops with an error, flash the same file again. Parts that are already correct are
skipped, so it continues close to where it stopped.

The file on the SD card is never changed.

## Saves

The game is patched while it is sent. The save code of the game then uses the working RAM at
the save address, and added code copies that RAM to free blocks of the flash chip.

| Save type of the game | Saving | Space in the chip |
| --- | --- | --- |
| EEPROM, FLASH 64 KiB, FLASH 128 KiB | Automatic. Wait about 2 seconds after the game has saved before switching off | 2 blocks for EEPROM, 6 for FLASH, plus the code |
| SRAM | Save in the game, then hold **L+R+SELECT+B** | 1 MiB, plus the code |

- **RAM is needed, a battery is not.** The cartridge needs RAM at the save address while the
  game runs. OpenFlash checks this and asks before it writes anything.
- **First start:** the RAM holds random data until the game has saved once. A game can
  report a corrupted save on its first start. Let it create a new one.
- **Flashing the same game again keeps its saves.** Flashing another game erases them.
- **Existing `.sav` files** cannot be put on the cartridge, and the save backup does not read
  the save areas of the flash chip.

A game cannot be patched when its save code is unknown, when it was already patched, or when
there is no room for the code and the save areas. A 16 MiB game fills the whole chip, so it only
works when libgbasave knows unused areas inside it. Otherwise OpenFlash asks **Flash
anyway?**. The game runs without saving when you continue.

| Tested with the patch planner | Result |
| --- | --- |
| Super Mario Advance 1 to 4, Metroid Fusion, most 4 and 8 MiB games | Can be patched |
| Pokemon LeafGreen, Sonic Advance 2 (16 MiB) | Can be patched, in known unused areas |
| Minish Cap, Mega Man Zero 4, Fire Emblem: The Sacred Stones, Kirby & the Amazing Mirror, Sonic Advance 3 (16 MiB) | No room |

## Messages

The title names the whole process: **Backup Layout**, **Backup Full Cart**, **Restore Layout**,
**Restore Full Backup** or **Erase Game** for the [Cart Tools](MULTICART.md#cart-tools). The status
line shows what happens at this moment:

| Status | Meaning |
| --- | --- |
| **CHECKING CART**, **CHECKING GAME**, **CHECKING BACKUP** | Looking at the cartridge, at the ROM file, or at the backup that was just made. Nothing is written |
| **SAFETY BACKUP** | Copying what the change can destroy to the SD card before a multi-game cartridge is changed. [Between 6 seconds and 1 minute](MULTICART.md#safety-backup) |
| **SEE TERMINAL** | Waiting for an answer in the terminal of the ESP32, only for processes that were started there |
| **READING CART**, **READING SAVE** | A dump or a backup |
| **READING GAME LIST**, **READING ALL SAVES** | The first parts of a backup of a multi-game cartridge |
| **ERASING CART**, **WRITING CART** | The game is written. Both alternate, because each block is erased before it is written |
| **ERASING SAVE** | Clearing the save of an erased game, or old saves from a place that is used again |
| **WRITING SAVE**, **WRITING GAME LIST** | The save memory or save place, and the menu of a multi-game cartridge |
| **FINISHING** | Closing the file and the cartridge |

Very short steps may not be visible.

An error has a title and up to three lines that say what to do:

| Message | Meaning |
| --- | --- |
| **Flash anyway?** | The game would not save, or the cartridge has no working RAM at the save address. The text says which. Nothing was changed yet. |
| **Can't write cart** | No supported chip answered. Nothing was changed. |
| **Not possible here** | OpenFlash runs from the cartridge itself, or in mGBA. |
| **ROM is too big** | The file is larger than the chip. Nothing was changed. |
| **Wrong version** | The ESP32 and the GBA run different versions. Use `./tools/run_hw.sh`. |
| **Can't read file**, **Can't read ROM** | The SD card failed or the file is gone. |
| **SD write failed** | The SD card is full or damaged. |
| **SD card not ready** | Insert the SD card and restart the ESP32. |
| **Erase failed**, **Write failed**, **Verify failed** | A block was still wrong after 4 erases. Clean the contacts and try again. The ESP32 log has the [details](#log). |
| **No answer** | Check the link cable, then try again. |

Multi-game cartridges have [more messages](MULTICART.md#messages).

## Wear and speed

Flash chips wear out by erasing, so only blocks with different content are erased.

- Each 16 KiB of the game is compared with the cartridge first. Matching parts are skipped.
- A blank block is written without an erase.
- A block with a difference is erased and written completely. 128 KiB is the smallest part
  this chip can erase.
- Blocks after the end of the game stay as they are, apart from the save code and save areas.

Comparing takes little time and an erase about 1.2 seconds, so this also makes flashing
faster. A flash of the same file only compares.

| One block of 128 KiB | Time |
| --- | --- |
| Reading the file | 0.5 to 0.6 s, the rest happens during the erase |
| Erasing | 1.2 s |
| Writing | 1.4 s |
| Measured result | About 40 KiB/s |

The chip sets the limit: erasing and writing alone allow about 50 KiB/s.

## How it works

The ESP32 has no connection to the cartridge. It reads the file, patches it and sends it. The
GBA does the erasing and writing.

1. **Find the chip.** The GBA asks each driver in the
   [list of chips](gba/src/flash_chips.cpp). An ID must appear on command and go away again, so
   ROM data cannot be mistaken for it.
2. **Prepare the save patch.** The GBA sends the chip's size, erase block and bank size. The
   ESP32 searches the file with libgbasave and answers with the position of the added code
   and the save areas. For games in its list of known games, it also checks the CRC32 of the
   whole file.
3. **Check the installed game.** When the start of the game and the save code are already on the
   cartridge, the save areas stay. Otherwise they are erased first, before anything else is
   written. This order is also safe when flashing is interrupted.
4. **Write.** The GBA asks for 16 KiB at a time over the [fast link](protocol/fast_link.h).
   Each block has a CRC32 and is asked for again when damaged. While the chip erases, the GBA
   already reads up to 48 KiB of the block into memory.
5. **Verify.** Each part is read back after writing. At the end of a flash block, the GBA reads
   it completely and compares its checksum with the received data.

### Saves in the flash chip

The chip cannot be read in the 1 MiB bank that it is writing. libgbasave therefore puts its code
and the save areas into different banks. EEPROM and FLASH games get several areas, SRAM games
one large one. The format inside the areas belongs to libgbasave. OpenFlash only erases them.

The patch comes from the streaming interface of libgbasave, which works with any file size in
little memory. The search for save code in libgbasave is based on SuperFW
(GPL-3.0-or-later). Check its license before you distribute firmware.

### Failed writes

1. The GBA writes missing words again, first 32 bytes at once, then word by word. A reported
   error does not matter when the data is right.
2. When a bit is 0 but must be 1, only an erase helps. The GBA erases that block and starts it
   again with the chip's safe way of writing, which it keeps until the end of the file.
3. After 4 erases of the same block it stops with an error.

### Log

The ESP32 log shows the save patch and each repeated block:

```text
Save patch: known game, save type EEPROM4K, code at 400000, saves at 500000
GBA DEBUG: Write failed: offset 008C6E0, status 0080, wanted 1234, got 0034, erases left 3
```

`unknown game` means that the game is not in libgbasave's list and was searched for its save
code. `not possible` means that it cannot be patched.

`status` is the last status of the chip: `0080` is success on the M36L0T7050 and `0000` means
that it stopped answering.

### M36L0T7050 rules

These come from GBABR, where they were found on real cartridges.

| Rule | Reason |
| --- | --- |
| Unlock a block before erasing or writing | All blocks are locked at power-on |
| Send "read array" to the 1 MiB bank in use | Each bank has its own mode |
| Always fill the whole write buffer, with `FFFF` for missing words | Some cartridges report errors for partial writes |
| Write 64 bytes, aligned to 64, and check them | On some cartridges the upper half overwrites the lower half while the chip reports success. These need 32 bytes |
| Write 32 bytes in the 64-byte windows ending in `7FC0`, `BFC0`, `FDC0`, `FEC0`, `FFC0`, and from `FF8000` also `DFC0`, `EFC0`, `F7C0`, `FBC0` | Large writes often fail there |
| In these windows, write the last word of each half in two steps | Some cartridges lose it otherwise |
| Slowest cartridge timing for commands | Used by the proven GBA code |
| Run from fast RAM | The ROM is not readable during a command |

## Commands

The format of each packet is in [common.h](protocol/common.h).

| Command | Request | Reply |
| --- | --- | --- |
| `OPEN_FILE` 0x0E | Path | Status, file size |
| `READ_FILE` 0x0F | Offset, size | Status, data |
| `READ_FAST` 0x10 | Offset, size, clock | Data over the fast link, then status |
| `PATCH_SAVE` 0x11 | Chip size, erase block, bank size, buttons | Status, result, positions of the code and the save areas |

`PATCH_SAVE` answers `NOT_FINISHED_YET` until the whole file has been searched. The GBA repeats it
until then. Afterwards `READ_FILE` and `READ_FAST` return the patched game, including the added
code after its end. `OPEN_FILE` removes the patch.

`READ_FILE` is the slow fallback over the UART. During a `READ_FAST` block the ESP32
disconnects its UART from the SI pin and drives the pin directly.

## Files

| File | Role |
| --- | --- |
| [flash_chip.h](gba/include/flash_chip.h) | Interface for every flash chip |
| [flash_chips.cpp](gba/src/flash_chips.cpp) | List of supported chips |
| [s29_flash.h](gba/include/s29_flash.h), [multi_cart.h](gba/include/multi_cart.h) | S29GL01GS, see [its files](MULTICART.md#files) |
| [m36_flash.h](gba/include/m36_flash.h), [m36_flash.bn_iwram.cpp](gba/src/m36_flash.bn_iwram.cpp) | M36L0T7050 driver |
| [cart_content.h](gba/include/cart_content.h), [cart_content.bn_iwram.cpp](gba/src/cart_content.bn_iwram.cpp) | Compare, blank check and checksum, the same for every chip |
| [cart_bus.h](gba/include/cart_bus.h) | Raw cartridge access, replaced in tests |
| [process_infos.h](gba/include/process_infos.h), [process_texts.cpp](gba/src/process_texts.cpp) | Kinds of processes and statuses, and their texts |
| [messages.h](gba/include/messages.h), [cart_messages.h](protocol/cart_messages.h) | Errors, questions and results |
| [process_info_api.cpp](gba/src/api/process_info_api.cpp) | Order of the steps, retries and progress |
| [save_patcher.cpp](esp32/openflash_esp32/src/save_patcher.cpp) | Runs libgbasave on the ESP32 |
| [request_handler.cpp](esp32/openflash_esp32/src/request_handler.cpp) | Answers all commands |
| [fast_port.bn_iwram.cpp](gba/src/communication/fast_port.bn_iwram.cpp), [gba_link.cpp](esp32/openflash_esp32/src/drivers/gba_link.cpp) | Fast link on both sides |

## Add a chip

1. Write a class that implements [`flash_chip`](gba/include/flash_chip.h), with
   [`m36_flash`](gba/include/m36_flash.h) as the example. Put its code in a `.bn_iwram.cpp`
   file, because the ROM is not readable during commands.
2. `detect()` must be false for every other cartridge and must not change its content.
3. In `info()`, set `size`, `save_block_size` and `bank_size`. Use 0 for `save_block_size` and
   `bank_size` when the chip cannot be read in one bank while another one is written, or when
   its write commands differ from the M36L0T7050. Games are then written without a save patch,
   after a question.
4. When the GBA cannot see the whole chip at once, override `map()`, with
   [`s29_flash`](gba/include/s29_flash.h) as the example.
5. For a chip with a bank selection and FRAM that works with the GBABR menu, implement
   [`multi_game_chip`](gba/include/flash_chip.h) instead. The game list, adding, erasing and
   backups then use it without changes, and the **Cart Tools** page appears. The format has a fixed size of 128 MiB and 128 KiB of
   FRAM, see [cart_layout.h](protocol/cart_layout.h).
6. Add an object of the class to the list in [flash_chips.cpp](gba/src/flash_chips.cpp).
7. Add tests like [test_m36_flash.cpp](gba/tests/test_m36_flash.cpp).

The screens, the ESP32 and the protocol need no change. Saves inside a chip with other
write commands need new save code in libgbasave first.

## Tests

| Command | Checks |
| --- | --- |
| `bash ./tools/build_gba_tests.sh` | The real M36L0T7050 driver on a virtual cartridge: erasing, writing, block sizes, lost zeros, failed writes, cartridges without 64-byte writes, refused commands and the ID check with other chips |
| `./tools/build_esp32_tests.sh` | The commands, including a small game that is patched and read back |

Both commands also run the [tests for multi-game cartridges](MULTICART.md#tests).

The first one needs [GBAVirtualCart](gba/tests/host/cart_bus.h) next to this repository, or its
path in `GBAVIRTUALCART`. The second one needs the [libgbasave submodule](BUILDING.md#libgbasave).

`./tools/run_virtual.sh` cannot flash: there, OpenFlash itself is the cartridge. For the
screens only, use the [mock build](BUILDING.md#gba-build-modes).

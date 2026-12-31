# Multi-game cartridges (S29GL01GS)

OpenFlashSD works with multi-game cartridges that were set up by GBABR on the
**S29GL01GS12TFIV1**: 128 MiB of flash in 4 banks of 32 MiB, with 128 KiB of FRAM for saves.
The menu of GBABR stays on the cartridge and keeps working.

| Action | What it does |
| --- | --- |
| **Cart Dump** | Copies the game that was played last |
| **Save Manager**, backup or restore | Only the save of the game that was played last |
| **Flash Cart** | Adds a game next to the others, with its own place for saves |
| **L** or **R**, then **Erase Game** | Removes a game with its save and frees the space |
| **L** or **R**, then **Backup Cart** or **Restore Cart** | Backs up or restores the game list, or the whole cartridge |

The [terminal of the ESP32](#terminal-commands) can do the same as the screens behind **L** and **R**.

**Status:** on a real cartridge, backups, restoring the game list and adding a game work, and the
**Cart Tools** screens open. Erasing, restoring everything and dumps are tested on a virtual
cartridge with the content of a real one, and not confirmed on a real one yet.

## Before the first use

1. Start OpenFlash on the GBA by multiboot with the cartridge inserted, and open the terminal
   with `./tools/monitor.sh COM16`.
2. Press **L**, choose **Backup Cart**, then **Full cart**, and wait about 20 minutes.
3. Type `cart list` and compare the games with the menu of the cartridge.
4. Copy the file from `/backup/cart` on the SD card to a PC.

If the list is wrong or a line starts with `WARNING`, do not flash anything.

## Cart Tools

Press **L** or **R** in the main menu to switch between **OpenFlashSD** and **Cart Tools**. **B**
goes back, too. The second page only exists when a multi-game cartridge is inserted. After
changing the cartridge, press **SELECT** to look again.

| Button | Choice | Result | Same in the terminal |
| --- | --- | --- | --- |
| **Erase Game** | A game from the list | Removes it with its save, see [Erase a game](#erase-a-game) | `cart erase` |
| **Backup Cart** | **Layout: list and saves** | Copies the game list and all saves, about 1 minute | `cart backup` |
| | **Full cart: 20 minutes** | Copies the whole chip and the save memory | `cart backup full` |
| **Restore Cart** | **Layout: game list only** | Writes the menu and the game list back. Games and saves are not touched | `cart restore menu` |
| | **All data in the file** | Writes everything in the backup back. **All saves return to that state** | `cart restore all` |

Backups go to `/backup/cart` on the SD card. **Restore Cart** opens this folder and shows only
backup files (`.ofc`). A layout backup contains no games, so only a full backup can bring back a
game.

A restore asks twice: before the file is chosen, and after the safety backup. The second
question shows what would change, for example `Games removed: 1`. **B** stops there and nothing
is changed. `Last save goes back.` means that the file only holds the save of the game that was
played last, see [Safety backup](#safety-backup).

`Incomplete games` in that question means that games of the old list are not at their place any
more. Press **B** and choose a newer backup.

## Safety backup

Before a change, OpenFlash copies what this change can destroy to `/backup/cart`. The ESP32 also
builds the new game list from this copy, so it cannot be switched off.

| Action | Copied first | Time |
| --- | --- | --- |
| Add a game, restore the layout | Game list and the save of the last played game | About 6 seconds |
| Erase a game on the screen | The same, and the saves of the erased game | 6 to 11 seconds |
| `cart erase` in the terminal | Game list and all saves, because the game is chosen afterwards | About 1 minute |
| Restore all data | Game list and all saves, because all of them are overwritten | About 1 minute |

The times are calculated for 115 KiB/s. The saves of the other games stay on the chip and are not
touched, so the short copy leaves them out. For a copy of all saves, use **Backup Cart**, then
**Layout**.

## Add a game

Choose **Flash Cart** and select the file, as for [other cartridges](FLASHING.md#steps).
OpenFlash then:

1. makes the short [safety backup](#safety-backup),
2. finds a place for the game and one for its saves, see [Placement](#placement),
3. writes these two places, which were free before, and checks them,
4. writes the new game list, in one step at the end.

Until step 4 the cartridge keeps its old list, so the other games stay usable.

**Turn the GBA off afterwards.** At the end of each process the cartridge locks its bank
selection, and only switching off opens it again. Until then, every action except the save
backup and restore shows **Cart is locked**.

## Erase a game

1. Press **L** in the main menu and choose **Erase Game**.
2. Select the game with **Up** and **Down** and press **A**. **Left** and **Right** move by a page.
   `Free` shows the space for new games and their saves. It can be split into several gaps.
3. Check the title in the question and press **A**, or **B** to go back. This is the only question.
4. The GBA makes the [safety backup](#safety-backup) and writes the new game list.
5. Turn the GBA off when **Game erased!** appears.

This takes the game out of the menu and frees its space. When the game was played last, the save
memory is cleared, too. All other games and saves stay.

The old data stays on the chip until a new game needs the space, and is erased then. This is
faster and wears the chip less.

**To undo it,** restore the safety backup before you add another game:

| The erased game | Restore Cart |
| --- | --- |
| Was not played last | **Layout: game list only** |
| Was played last | **All data in the file**, which also brings its newest save back |

Later the space may be used, so keep the `.gba` file. A game that is added again starts with an
empty save.

To replace a game, erase it and add the new file.

## Terminal commands

The GBA does the work, so leave it in the main menu. It asks for a new command once per second.

| Command | Result |
| --- | --- |
| `cart backup` | Copies the game list and all saves to `/backup/cart/cart_0001.ofc`, the next one to `cart_0002.ofc` and so on |
| `cart backup full` | Copies the whole chip and the FRAM: 128 MiB, about 20 minutes |
| `cart files` | Shows the backups, and if they hold the `whole chip`, `list and saves` or only `list and last save` |
| `cart list [file]` | Shows the games in a backup, their places and the last played one. Warns about games that are not at their place. Only reads the SD card |
| `cart restore menu [file]` | Writes the menu and the game list back. Games and saves are not touched |
| `cart restore all [file]` | Writes everything in the backup back. **All saves return to that state** |
| `cart erase` | Removes one game with its save, see [Erase a game](#erase-a-game) |
| `yes`, `no`, a number | Answers a question. The GBA shows **SEE TERMINAL** while it waits |

Without a file name, the newest backup with a usable list is used. `cart restore all` takes the
newest one with the saves of all games. A restore first makes a [safety backup](#safety-backup) and shows what would change, for example games that would disappear
from the menu. Only parts that differ are written.

## After an error or a power failure

| What stopped | What to do |
| --- | --- |
| Anything on this cartridge | **Before you start a game, back up the save once in OpenFlash.** The last save can have 4 wrong bytes, and this repairs them. The terminal shows a warning when it is needed |
| Adding a game | Repair the save as above, then flash the game again. The old games are still there |
| Adding a game, and the menu does not start | Restore the layout. The power failed in the few seconds in which the menu was written |
| Erasing a game | Repair the save as above. When the game is gone from the menu, its space is already free and nothing else is needed. When it is still there, erase it again |
| Erasing a game, and the menu does not start | Restore the layout, then erase the game again. All games are still there |
| Restoring the layout | Repeat it |
| Restoring everything | Repeat it with the same file |

Keep the SD card in the ESP32 until this is done, because the right bytes are on it.

To restore the layout, press **L**, then choose **Restore Cart** and **Layout: game list only**,
or type `cart restore menu`. This only writes the list. When games were added or erased after that
backup, the old list does not fit any more. The question then shows `Incomplete games`, or a
`WARNING` in the terminal. Answer no and choose a newer file.

## Saves

libgbasave patches the game while it is written, so that it saves in the FRAM. The file on the SD
card is never changed.

| Save type of the game | On the cartridge |
| --- | --- |
| SRAM | Works without a change |
| EEPROM 512 bytes and 8 KiB | The read and write functions use the FRAM |
| FLASH 64 KiB | All save functions use the first half of the FRAM |
| FLASH 128 KiB | All save functions use both halves. This adds 736 bytes of code after the game or in a blank part of it |
| None | Not changed, no save place, no question |

- **Game hacks** made with a newer compiler, like Azul Agua or Emerald Seaglass, are supported. Their
  save functions are identified by what they do.
- **Games that were patched before** by another tool are not patched again. OpenFlash asks **Flash
  anyway?** and gives them a save place for the whole FRAM. Use the original file when you have it.
- **A game that was added without a patch** keeps not saving. Erase it and add it again.

The terminal shows the result while a game is added:

```text
Save patch for FRAM: ready, unknown game, save type FLASH1M
```

`unknown game` only means that the game is not in the list of libgbasave and was searched.

| Reason after `not possible` | Meaning |
| --- | --- |
| `save code not found` | The save functions were replaced or are not the ones from Nintendo |
| `this game should save, but no save code was found` | The original game saves, but this file has no save functions |
| `no free space in the ROM` | A 32 MiB game with FLASH 128 KiB has no known blank part |
| `not enough memory` | Restart the ESP32 and try again |

## Limits

- The cartridge must already have the menu of GBABR. OpenFlash does not set up empty
  cartridges. Use GBABR for that.
- A game with the same game code can only be added after the old one was erased.
- A game without a save leaves no trace of being played last. Dump and save backup then use
  the last game with a save, or show **No last game**.
- A dump contains the game as it is on the cartridge, including its save patch.
- A save can only be restored when its size is the save size of the last played game.
- A few games stop when the cartridge sends an interrupt. OpenFlash changes them like GBABR
  does. When it finds no way, as for Sonic Advance 3, the terminal shows `no fix found` and
  the game may stop.
- The function of GBABR that rebuilds a lost save place needs a blank block. It skips free blocks
  that still hold the data of an erased game.
- Every flash, erase and restore leaves a backup on the SD card. Delete old ones on a PC.

## Messages

| Message | Meaning |
| --- | --- |
| **Cart is locked** | Turn the GBA off and start OpenFlash again. |
| **Already on cart** | A game with this game code is in the list. Erase it first to replace it. |
| **Cart is full** | No free place is large enough. The message shows the needed and the largest free size. A game needs one piece inside a 32 MiB bank. Erase a game first. |
| **Game list is full** | The menu has room for 32 games. Erase one first. |
| **ROM is too big** | One game can have 32 MiB. |
| **Flash anyway?** | The save code of this game was not found, so it may not save. The terminal shows [the reason](#saves). Nothing was changed yet. |
| **No game list** | The cartridge has no GBABR menu, or writing the list was interrupted. **If it had games, [restore the layout](#cart-tools)** and do not set it up again. |
| **Game list damaged** | The list or the menu is incomplete, or has an unknown format. [Restore the layout](#cart-tools). |
| **Unfinished work** | GBABR has to complete an operation on this cartridge first. |
| **No last game** | See [Limits](#limits). |
| **No games** | There is nothing to erase. |
| **List doesn't match** | The list names a game that is not at its place. The terminal shows the first such game, and `cart list` all of them, see [below](#when-the-list-does-not-match). |
| **Wrong save file** | The size does not fit the last played game. |
| **Backup is damaged** | The safety backup or the file to restore has a wrong checksum. |
| **Backup has no list** | Choose another backup. |
| **Backup too small** | The file only holds the save of the game that was played last at that time. Another game was played since then, and its save would be lost. Choose a file with all saves, or restore only the layout. |
| **Plan refused**, **New list is wrong** | The GBA or the ESP32 noticed a mistake in the planned changes. The old list is still there. |
| **Stopped** | A question was answered with **B**, or with `no` in the terminal. |
| **Save memory error**, **Save write failed** | The FRAM did not keep the data. Turn the GBA off, then back up or restore the save again. |

Except for the last line, nothing was changed when these appear. [Flash a cartridge](FLASHING.md#messages)
explains the status line and the messages for all cartridges.

### When the list does not match

Before it adds a game, OpenFlash compares the game code of every game in the list with the code
at its place on the chip. GBABR does the same. One difference is enough to stop, because then
either the list is wrong or the chip was read wrongly, and free places cannot be trusted.

`cart list` shows both codes, and every place where the wanted code is:

```text
WARNING: FIRST should be at 0400000 with code ABCE, but the code there is DEFE
  Code ABCE is at 3200000
```

| The code there | Likely reason |
| --- | --- |
| `FFFFFFFF` | The place is empty |
| The code of another game | Another bank was read, or the game was replaced |
| Any other value | The chip was read wrongly, or the game was changed after it was installed |

## How it works

### Layout

The chip is divided into 256 blocks of 512 KiB.

| Place | Content |
| --- | --- |
| Block 0, `000000` | Menu, with the game list at `000180` and long names at `01F000` |
| Block 0, `020000` | Owner log: whose save is in the FRAM |
| Blocks of a game | A power of two, aligned to its size, inside one bank |
| Vault, one block for each game with a save | Its saves while another game is played |
| FRAM | The newest save of the last played game |

When another game starts, the menu copies the FRAM to the vault of the old game and loads the
vault of the new one. OpenFlash therefore only needs the FRAM for the active game. It never
writes to the vault of a game that is in the list, except when everything is restored.

### Placement

The rules are the same as in GBABR, so both tools can be used in turn.

- **Game:** the smallest free gap that is large enough, in any bank. This keeps large gaps
  free for large games.
- **Saves:** the last free block of the chip, except block 255.
- **Save code:** libgbasave [patches the game](#saves). It first looks for the game in its list, then
  for the known save functions, and last for FLASH 128 KiB functions by what they do. The last step
  needs 24 KiB of memory on the ESP32 for a moment. A game without a result stays unpatched and gets a
  vault for the whole FRAM.

### Who decides

The ESP32 checks the safety backup, chooses the places and builds the new list. The GBA checks
the result on its own before it writes:

| Process | Order | What the GBA checks |
| --- | --- | --- |
| Add | Save place, game, list | Only free blocks are used, all old entries are unchanged, the list comes last |
| Erase | List, owner log, FRAM | Only one game leaves the list, all other entries are unchanged, no game or save place is written |

When the game was chosen on the screen, the GBA also checks that the plan removes exactly this
one. With this order, a game that is in the list is always complete. The owner log and the FRAM are
only part of it when the erased game was played last. Every written block is read back.

### The four save bytes

Writing to bytes 2 to 5 of the save memory selects the bank, but also changes the save there.
The ESP32 keeps the right bytes in `/backup/cart/open.bin` while a process runs. At the end the
GBA locks the bank selection and writes them back. After an interrupted process, the next one
gets them from that file, as long as no other game was started in between.

### Commands

| Command | Request | Reply |
| --- | --- | --- |
| `GET_JOB` 0x12 | Nothing | Status, command from the terminal |
| `OPEN_CART` 0x13 | Newest owner, 4 save bytes | Status, the right save bytes |
| `CLOSE_CART` 0x14 | Nothing | Status |
| `PLAN_CART` 0x15 | Add a game, erase one or restore | Status, save patch, list of parts to erase or write |

`PLAN_CART` answers `NOT_FINISHED_YET` while it checks files or waits for an answer, with a byte
that says which. A job from the terminal sends only the action. The **Cart Tools** screens add the
chosen game or file, and get the question as text. After **A**, the GBA sends the same request
again, marked as confirmed. An error comes with the text for the screen. Afterwards
`READ_FILE` and `READ_FAST` return the new content by chip address. The exact format is in
[common.h](protocol/common.h).

### S29GL01GS rules

These come from GBABR, where they were found on real cartridges.

| Rule | Reason |
| --- | --- |
| Write 512 bytes at once, 256 after an error | Some cartridges fail with the full buffer |
| No interrupts while the write buffer is filled | Any other access ends the write |
| Compare the banks after selecting them | A locked selection does not react and would show the wrong bank |
| Lock the selection before writing a save | Bytes 2 to 5 would select another bank |

### Files

| File | Role |
| --- | --- |
| [cart_layout.h](protocol/cart_layout.h), [cart_layout.cpp](protocol/cart_layout.cpp) | Format of the cartridge and of the backup files, with all checks |
| [s29_flash.h](gba/include/s29_flash.h), [s29_flash.bn_iwram.cpp](gba/src/s29_flash.bn_iwram.cpp) | Flash chip, bank selection and FRAM |
| [multi_cart.h](gba/include/multi_cart.h), [multi_cart.cpp](gba/src/multi_cart.cpp) | Active game, backup content and checks on the GBA |
| [cart_plan.h](gba/include/cart_plan.h), [cart_plan.cpp](gba/src/cart_plan.cpp) | Checks what the ESP32 wants to change |
| [process_info_api.cpp](gba/src/api/process_info_api.cpp) | Order of the steps |
| [main_menu_scene.cpp](gba/src/scenes/main_menu_scene.cpp) | Main menu with the **Cart Tools** page |
| [cart_choice_scene.cpp](gba/src/scenes/cart_choice_scene.cpp), [choice_scene.cpp](gba/src/scenes/choice_scene.cpp) | Screens of **Backup Cart** and **Restore Cart**, and the two buttons they share with the Save Manager |
| [cart_games_scene.cpp](gba/src/scenes/cart_games_scene.cpp) | List of games in **Erase Game** |
| [cart_messages.h](protocol/cart_messages.h) | Messages that both sides use |
| [cart_manager.h](esp32/openflash_esp32/src/cart_manager.h), [cart_manager.cpp](esp32/openflash_esp32/src/cart_manager.cpp) | Adding, erasing and restoring, questions in the terminal |
| [cart_backup.h](esp32/openflash_esp32/src/cart_backup.h), [cart_backup.cpp](esp32/openflash_esp32/src/cart_backup.cpp) | Reads and checks backup files |
| [cart_list.h](esp32/openflash_esp32/src/cart_list.h), [cart_list.cpp](esp32/openflash_esp32/src/cart_list.cpp) | Adds and removes entries of the game list |
| [terminal.cpp](esp32/openflash_esp32/src/terminal.cpp) | Terminal commands |
| [game_fixes.cpp](esp32/openflash_esp32/src/game_fixes.cpp) | Changes for the cartridge interrupt and slow access |

## Tests

| Test | Checks |
| --- | --- |
| [test_s29_flash.cpp](gba/tests/test_s29_flash.cpp) | The real driver on a virtual cartridge: all banks, damaged lists, backup content, the four save bytes, refused plans for adding and erasing, the chosen game |
| [test_cart.cpp](esp32/tests/test_cart.cpp) | Placement, new list, erasing, refused cartridges, damaged backups, restoring, choices from the screen and from the terminal, interrupted processes |

Run them with `bash ./tools/build_gba_tests.sh` and `./tools/build_esp32_tests.sh`. Both use the
same small [made-up cartridge](protocol/tests/made_up_cart.h).

Both sides were also tested together on a copy of a real cartridge, with a test program that is
not part of this repository:

- Each of its 10 games was erased as on the screen. Only the game list changed, and for the last
  played game also the owner log and the FRAM.
- Undoing each of them brought back exactly the same bytes, games and saves.
- The patched save functions of 477 game files ran on the virtual cartridge, with a small emulated
  CPU: 385 with EEPROM, 48 with FLASH 64 KiB and 44 with FLASH 128 KiB. Erasing, writing and
  reading gave the right data, for FLASH 128 KiB in both halves of the FRAM. The games themselves
  were not played. The Classic NES Series has its own copy protection, which this does not test.
- The power was cut at 5 points while adding a game. No other game or save changed, except for the
  4 bytes that the next process repairs. After a cut inside the game list, restoring the layout
  brings the old state back. Cuts while erasing were not tested with the current order.

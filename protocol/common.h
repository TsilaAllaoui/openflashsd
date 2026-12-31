#ifndef COMMON_H
#define COMMON_H

#include <cstdint>
#include <cstddef>

namespace openflash
{
    static constexpr uint8_t magic_0 = 'O';
    static constexpr uint8_t magic_1 = 'F';

    static constexpr uint8_t current_protocol_version = 1;
    constexpr size_t header_size = 7;
    constexpr size_t crc_size = 2;
    constexpr size_t minimum_packet_size = header_size + crc_size;

    static constexpr uint16_t max_payload_size = 4096;
    constexpr size_t max_packet_size = minimum_packet_size + max_payload_size;

    // GET_ROM_INFO: the request is a length-prefixed path. The reply is a status
    // byte, followed on success by the raw cartridge header of that file.
    constexpr size_t rom_header_size = 0xC0;

    enum class command : uint8_t
    {
        PING = 0x01,
        LIST_FILES = 0x03,
        GET_ROM_INFO = 0x04,
        DEBUG = 0x09, // Text for the terminal of the ESP32. No reply.

        // Backup upload from the GBA, one file at a time. Every reply starts with a status byte.
        // BEGIN_FILE: u32 size, string path. The reply adds the path actually used.
        // WRITE_FILE: u32 offset, data. Repeating the last block is allowed.
        // END_FILE:   empty. Keeps a complete file and deletes a partial one.
        BEGIN_FILE = 0x0A,
        WRITE_FILE = 0x0B,
        END_FILE = 0x0C,

        // WRITE_FAST: u32 offset, u16 size, u16 clock in kHz. The data does not follow in the
        // packet but over the fast link, see fast_link.h. The reply is the same as WRITE_FILE.
        WRITE_FAST = 0x0D,

        // File download to the GBA, to flash a cartridge. Every reply starts with a status byte.
        // OPEN_FILE: string path. The reply adds the u32 file size.
        // READ_FILE: u32 offset, u16 size. The reply adds the data, 0xFF past the end of the file.
        // READ_FAST: u32 offset, u16 size, u16 clock in kHz. The data goes over the fast link, then
        //            the reply only holds the status. After an error there is no fast transfer.
        OPEN_FILE = 0x0E,
        READ_FILE = 0x0F,
        READ_FAST = 0x10,

        // PATCH_SAVE: after OPEN_FILE. Makes the game save inside the flash chip of the cartridge.
        //   Request: u32 chip size, u32 erase block size, u32 size of the banks that stay readable
        //   while another one is written, u16 KEYINPUT value of the buttons for SAVE_WITH_BUTTONS.
        //   Reply: NOT_FINISHED_YET while the file is checked, then send the same request again.
        //   At the end OK, u8 save_patch. The next fields only follow when the game was changed:
        //   u32 offset and u32 size of the added code, u32 size of one save area, u8 number of save
        //   areas, u32 offset of each. READ_FILE and READ_FAST then return the changed game, which
        //   can continue after the end of the file. The save areas must be erased, not written.
        PATCH_SAVE = 0x11,

        // Multi-game cartridges, see cart_layout.h. Every reply starts with a status byte.
        // GET_JOB: empty. The reply adds the u8 cart_job that was typed into the terminal of the
        //   ESP32. Each job is only delivered once.
        // OPEN_CART: u32 key and u32 generation of the newest owner record, bytes 2 to 5 of the FRAM.
        //   Selecting a part of the chip overwrites these bytes. The reply holds the right ones: the
        //   same, or older ones when a process with the same owner did not finish.
        // CLOSE_CART: empty. The bytes are back in the FRAM.
        // PLAN_CART: u8 cart_action, after a backup file of this cartridge is complete. INSTALL adds
        //   the game of OPEN_FILE. RESTORE and ERASE without more fields use the terminal of the
        //   ESP32. When they were chosen on the screen of the GBA, these fields follow:
        //   u8 confirmed, then for RESTORE u8 everything (0: only the game list) and the string path
        //   of the backup, or for ERASE the u32 save_key of the game, see cart_layout.h.
        //   Repeat it while the reply is NOT_FINISHED_YET, which adds the u8 plan_state. When the
        //   state is WAITING_FOR_ANSWER and the choice came from the screen, a string with the
        //   question follows. Repeat the request with confirmed = 1 to accept it.
        //   ERROR adds a string for the user, see max_message_size. OK adds u8 save_patch,
        //   u8 number of parts, then for each u8 cart_part_kind, u32 address and u32 size, in the
        //   order in which they must be done.
        //   READ_FILE and READ_FAST then use the addresses of parts to write as offsets.
        GET_JOB = 0x12,
        OPEN_CART = 0x13,
        CLOSE_CART = 0x14,
        PLAN_CART = 0x15
    };

    enum class cart_job : uint8_t
    {
        NONE = 0,
        BACKUP = 1,      // The game list and all saves
        FULL_BACKUP = 2, // The whole chip
        RESTORE = 3,     // Only the game list
        ERASE = 4,       // One game with its save
        FULL_RESTORE = 5 // Everything that the backup file holds
    };

    enum class cart_action : uint8_t
    {
        INSTALL = 0,
        RESTORE = 1,
        ERASE = 2
    };

    // What the ESP32 is doing while a plan is not ready.
    enum class plan_state : uint8_t
    {
        CHECKING_BACKUP = 0,
        CHECKING_GAME = 1,
        WAITING_FOR_ANSWER = 2 // In the terminal, or on the screen when the question follows
    };

    enum class cart_part_kind : uint8_t
    {
        WRITE = 0,
        ERASE = 1
    };

    constexpr int max_cart_parts = 40;

    // A message for the user: a short title, then up to three lines with details or advice, all
    // separated by line feeds. The title fits on the screen with 17 characters, the others with 21.
    constexpr int max_message_size = 96;

    enum class save_patch : uint8_t
    {
        NO_SAVE = 0,          // No save code in this file
        UNSUPPORTED = 1,      // The file is sent unchanged
        SAVE_AUTOMATICALLY = 2,
        SAVE_WITH_BUTTONS = 3
    };

    constexpr int max_save_areas = 16;

    enum class status : uint8_t
    {
        OK = 0x00,
        ERROR = 0x01,
        INVALID_COMMAND = 0x02,
        INVALID_PAYLOAD = 0x03,
        NOT_FOUND = 0x04,
        NOT_READY = 0x05,
        NOT_FINISHED_YET = 0x06,
        DEBUG = 0x07,
        TRANSFER_ERROR = 0x08 // The fast link data arrived damaged, send it again
    };

    enum class file_type : uint8_t
    {
        NORMAL_FILE = 0,
        FOLDER = 1,
        GBA_FILE = 2,
        SAVE_FILE = 3,
        CART_BACKUP_FILE = 4 // Of a multi-game cartridge, see backup_header in cart_layout.h
    };
}

#endif // COMMON_H
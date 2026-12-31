#ifndef PROCESS_INFOS_H
#define PROCESS_INFOS_H

namespace openflash
{
    struct time
    {
        int minutes;
        int seconds;
    };

    // What is really being done at this moment. The texts are in process_texts.cpp.
    enum class process_status
    {
        CHECKING_CART,
        CHECKING_GAME,   // The ESP32 reads the ROM file and looks for its save code
        CHECKING_BACKUP, // The ESP32 checks the backup that was just made
        SEE_TERMINAL,    // Waiting for an answer in the terminal of the ESP32
        READING_MENU,    // The game list and the start of each game, for a backup of a multi-game cartridge
        READING_SAVES,   // All of them
        SAFETY_BACKUP,   // Copying the game list and the saves that are at risk before something is changed
        READING_CART,
        READING_SAVE,
        ERASING_CART,
        ERASING_SAVE,
        WRITING_CART,
        WRITING_SAVE,
        WRITING_MENU,
        FINISHING
    };

    enum class process_type
    {
        DUMPING,
        FLASHING,
        BACKUP_SAVE,
        RESTORE_SAVE,

        // Multi-game cartridges, started from Cart Tools or from the terminal of the ESP32
        CART_BACKUP,       // The game list and all saves
        CART_FULL_BACKUP,  // The whole chip
        CART_RESTORE,      // Only the game list
        CART_FULL_RESTORE, // Everything in the backup file
        CART_ERASE         // One game with its save
    };

    // Stopping these is harmless. Stopping another one can leave a broken cartridge.
    constexpr bool only_reads_cart(process_type type)
    {
        return type == process_type::DUMPING || type == process_type::BACKUP_SAVE || type == process_type::CART_BACKUP
               || type == process_type::CART_FULL_BACKUP;
    }

    struct process_infos
    {
        int progress;
        int speed;
        time elapsed_time;
        process_status status;
        process_type type;
    };
}

#endif // PROCESS_INFOS_H

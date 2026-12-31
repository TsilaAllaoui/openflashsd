#include "process_texts.h"

#include "cart_messages.h"
#include "messages.h"

namespace openflash
{
    namespace gba
    {
        namespace process_texts
        {
            bn::string_view get_title(process_type type)
            {
                switch (type)
                {
                    case process_type::DUMPING:
                        return "Dump Cartridge";

                    case process_type::FLASHING:
                        return "Flashing Cartridge";

                    case process_type::BACKUP_SAVE:
                        return "Backup Save";

                    case process_type::RESTORE_SAVE:
                        return "Restore Save";

                    case process_type::CART_BACKUP:
                        return "Backup Layout";

                    case process_type::CART_FULL_BACKUP:
                        return "Backup Full Cart";

                    case process_type::CART_RESTORE:
                        return "Restore Layout";

                    case process_type::CART_FULL_RESTORE:
                        return "Restore Full Backup";

                    case process_type::CART_ERASE:
                        return "Erase Game";

                }

                return "";
            }

            bn::string_view get_status(process_status status)
            {
                switch (status)
                {
                    case process_status::CHECKING_CART:
                        return "CHECKING CART";

                    case process_status::CHECKING_GAME:
                        return "CHECKING GAME";

                    case process_status::CHECKING_BACKUP:
                        return "CHECKING BACKUP";

                    case process_status::SEE_TERMINAL:
                        return "SEE TERMINAL";

                    case process_status::READING_MENU:
                        return "READING GAME LIST";

                    case process_status::READING_SAVES:
                        return "READING ALL SAVES";

                    case process_status::SAFETY_BACKUP:
                        return "SAFETY BACKUP";

                    case process_status::READING_CART:
                        return "READING CART";

                    case process_status::READING_SAVE:
                        return "READING SAVE";

                    case process_status::ERASING_CART:
                        return "ERASING CART";

                    case process_status::ERASING_SAVE:
                        return "ERASING SAVE";

                    case process_status::WRITING_CART:
                        return "WRITING CART";

                    case process_status::WRITING_SAVE:
                        return "WRITING SAVE";

                    case process_status::WRITING_MENU:
                        return "WRITING GAME LIST";

                    case process_status::FINISHING:
                        return "FINISHING";
                }

                return "";
            }

            bn::string_view get_result(process_type type)
            {
                switch (type)
                {
                    case process_type::DUMPING:
                        return "Dump complete!";

                    case process_type::FLASHING:
                        return "Flash complete!";

                    case process_type::RESTORE_SAVE:
                    case process_type::CART_RESTORE:
                    case process_type::CART_FULL_RESTORE:
                        return "Restore complete!";

                    case process_type::CART_ERASE:
                        return "Game erased!";

                    default:
                        return "Backup complete!";
                }
            }

            bn::string_view get_list_problem(multi_cart::state state)
            {
                switch (state)
                {
                    case multi_cart::state::NOT_FOUND:
                        return messages::no_game_list;

                    case multi_cart::state::DAMAGED:
                        return cart_messages::list_damaged;

                    case multi_cart::state::UNFINISHED:
                        return cart_messages::list_unfinished;

                    default:
                        return "";
                }
            }
        }
    }
}

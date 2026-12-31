#ifndef PROCESS_TEXTS_H
#define PROCESS_TEXTS_H

#include "bn_string_view.h"

#include "multi_cart.h"
#include "process_infos.h"

namespace openflash
{
    namespace gba
    {
        // Everything the progress screen says about a process. A new process_type or process_status only
        // needs its texts here. Errors and questions are in messages.h.
        namespace process_texts
        {
            bn::string_view get_title(process_type type);
            bn::string_view get_status(process_status status);
            bn::string_view get_result(process_type type); // At 100%

            // Why the game list cannot be used, empty when it can.
            bn::string_view get_list_problem(multi_cart::state state);
        }
    }
}

#endif // PROCESS_TEXTS_H

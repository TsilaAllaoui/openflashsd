#ifndef TERMINAL_H
#define TERMINAL_H

#include <string>

#include "cart_manager.h"

namespace openflash
{
    namespace esp32
    {
        // Commands typed into the USB serial monitor. Type help for the list.
        class terminal
        {
        private:
            cart_manager &_cart;
            std::string _line;

            void run(const std::string &line);

        public:
            explicit terminal(cart_manager &cart);
            void feed(char character);
        };
    }
}

#endif // TERMINAL_H

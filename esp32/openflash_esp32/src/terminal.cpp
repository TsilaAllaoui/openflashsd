#include "terminal.h"

#include <Arduino.h>

#include <sstream>
#include <vector>

namespace openflash
{
    namespace esp32
    {
        namespace
        {
            constexpr const char
                *help_text = "Commands for multi-game cartridges:\n"
                             "  cart backup               Copy the game list and all saves to /backup/cart\n"
                             "  cart backup full          Copy the whole chip, about 20 minutes\n"
                             "  cart files                Show the backups\n"
                             "  cart list [file]          Show the games in a backup\n"
                             "  cart restore menu [file]  Write the game list back, games and saves stay\n"
                             "  cart restore all [file]   Write everything in the backup back, with its saves\n"
                             "  cart erase                Remove a game with its save and free its space\n"
                             "  yes, no or a number       Answer a question\n"
                             "Without a file name, the newest backup with a usable list is used.\n"
                             "The GBA does the work, so leave it in the main menu.";
        }

        terminal::terminal(cart_manager &cart) :
            _cart(cart)
        {
        }

        void terminal::feed(char character)
        {
            if (character != '\n' && character != '\r')
            {
                if (_line.size() < 128)
                    _line += character;

                return;
            }

            const std::string line = _line;
            _line.clear();
            run(line);
        }

        void terminal::run(const std::string &line)
        {
            std::istringstream stream(line);
            std::vector<std::string> words;
            std::string word;

            while (stream >> word)
                words.push_back(word);

            if (words.empty())
                return;

            const size_t count = words.size();
            const std::string action = words[0] == "cart" && count > 1 ? words[1] : "";
            const std::string option = count > 2 ? words[2] : "";

            const bool number = words[0].size() < 4 && words[0].find_first_not_of("0123456789") == std::string::npos;

            if (count == 1 && (words[0] == "yes" || words[0] == "no"))
                _cart.answer(words[0] == "yes");
            else if (count == 1 && number)
                _cart.choose_game(std::stoi(words[0]));
            else if (action == "backup" && (count == 2 || (count == 3 && option == "full")))
                _cart.request_backup(count == 3);
            else if (action == "files" && count == 2)
                _cart.show_files();
            else if (action == "list" && count <= 3)
                _cart.show_games(option);
            else if (action == "restore" && count <= 4 && (option == "menu" || option == "all"))
                _cart.request_restore(option == "all", count == 4 ? words[3] : "");
            else if (action == "erase" && count == 2)
                _cart.request_erase();
            else
                Serial.println(help_text);
        }
    }
}

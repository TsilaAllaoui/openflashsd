#ifndef CART_GAMES_SCENE_H
#define CART_GAMES_SCENE_H

#include "bn_optional.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sprite_ptr.h"
#include "bn_sprite_text_generator.h"
#include "bn_vector.h"

#include "cart_layout.h"
#include "constants.h"
#include "scenes/i_scene.h"
#include "utilities/pop_up.h"

namespace openflash
{
    namespace gba
    {
        // Cart Tools: the games on a multi-game cartridge, to erase one. Looks like the file browser.
        class cart_games_scene : public i_scene
        {
        private:
            bn::optional<bn::regular_bg_ptr> _background;
            bn::optional<pop_up> _pop_up;
            bn::sprite_text_generator _text_generator;
            bn::vector<bn::sprite_ptr, 16> _title_sprites;
            bn::vector<bn::sprite_ptr, 64> _text_sprites;
            bn::vector<bn::sprite_ptr, max_file_count_pagination> _icons;
            bn::vector<bn::sprite_ptr, 2> _sprites; // Header icon and cursor
            int _count = 0;
            int _index = 0;

            const cart_layout::config &get_list() const;
            void show_page();
            void select(int index);
            void ask();
            void erase();

        public:
            cart_games_scene();
            virtual ~cart_games_scene() = default;
            virtual void enter();
            virtual void exit();
            virtual void update();
            virtual void render();
            virtual scene_type get_scene_type();
            virtual void set_title(const bn::string_view &title);
        };
    }
}

#endif // CART_GAMES_SCENE_H
#ifndef CHOICE_SCENE_H
#define CHOICE_SCENE_H

#include "bn_optional.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sprite_item.h"
#include "bn_sprite_ptr.h"
#include "bn_sprite_text_generator.h"
#include "bn_string_view.h"
#include "bn_vector.h"

#include "constants.h"
#include "scenes/i_scene.h"
#include "scenes/scene_type.h"
#include "utilities/pop_up.h"

namespace openflash
{
    namespace gba
    {
        // A screen with two large buttons, one above the other. Each one shows an arrow between the
        // cartridge and the place where the data is stored.
        class choice_scene : public i_scene
        {
        public:
            struct button
            {
                bn::string_view text;
                const bn::sprite_item &storage;
                bool to_cart; // Direction of the arrow
            };

            struct layout
            {
                bn::string_view title;
                const bn::sprite_item &icon;
                bn::string_view hint;
                button buttons[2];
            };

        private:
            const layout &_layout;
            scene_type _type;
            bn::optional<bn::regular_bg_ptr> _background;
            bn::optional<bn::regular_bg_ptr> _big_selector_bg;
            bn::optional<pop_up> _pop_up;
            bn::sprite_text_generator _text_generator_8x16;
            bn::sprite_text_generator _text_generator_8x8;
            bn::vector<bn::sprite_ptr, choice_scene_max_text_sprite_count> _text_sprites;
            bn::vector<bn::sprite_ptr, 7> _sprites;
            int _index = 0;

            void add_button(const button &item, int y);
            void move_selector(int index);

        protected:
            choice_scene(scene_type type, const layout &screen);
            bool is_asking() const;

            // Shown before choose() is called.
            virtual bn::string_view get_question(int index) const = 0;
            virtual void choose(int index) = 0;

        public:
            virtual ~choice_scene() = default;
            virtual void enter();
            virtual void exit();
            virtual void update();
            virtual void render();
            virtual scene_type get_scene_type();
            virtual void set_title(const bn::string_view &title);
        };
    }
}

#endif // CHOICE_SCENE_H
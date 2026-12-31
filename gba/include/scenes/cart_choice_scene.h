#ifndef CART_CHOICE_SCENE_H
#define CART_CHOICE_SCENE_H

#include "scenes/choice_scene.h"

namespace openflash
{
    namespace gba
    {
        // Cart Tools: how much of a multi-game cartridge to back up.
        class cart_backup_scene : public choice_scene
        {
        protected:
            virtual bn::string_view get_question(int index) const;
            virtual void choose(int index);

        public:
            cart_backup_scene();
        };

        // Cart Tools: how much of a backup to restore. The file is chosen next, in the file browser.
        class cart_restore_scene : public choice_scene
        {
        protected:
            virtual bn::string_view get_question(int index) const;
            virtual void choose(int index);

        public:
            cart_restore_scene();
        };
    }
}

#endif // CART_CHOICE_SCENE_H
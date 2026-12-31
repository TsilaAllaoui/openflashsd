#ifndef SAVE_PROCESS_SELECTION_SCENE_H
#define SAVE_PROCESS_SELECTION_SCENE_H

#include "bn_optional.h"

#include "scenes/choice_scene.h"

namespace openflash
{
    namespace gba
    {
        // Backup or restore the save of the game on the cartridge.
        class save_process_selection_scene : public choice_scene
        {
        private:
            request_status _request_status = request_status::IDLE;
            bn::optional<pop_up> _loading_pop_up;

            void request_cart_infos();

        protected:
            virtual bn::string_view get_question(int index) const;
            virtual void choose(int index);

        public:
            save_process_selection_scene();
            virtual ~save_process_selection_scene() = default;
            virtual void enter();
            virtual void exit();
            virtual void update();
        };
    }
}

#endif // SAVE_PROCESS_SELECTION_SCENE_H
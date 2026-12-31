#include "cart_content.h"

#include "cart_bus.h"

namespace openflash
{
    namespace gba
    {
        namespace cart_content
        {
            state compare(uint32_t offset, const uint32_t *data, int size)
            {
                bool same = true;
                bool blank = true;

                for (int i = 0; i < size / 4 && (same || blank); ++i)
                {
                    const uint32_t current = cart_bus::read32(offset + i * 4);

                    if (current != data[i])
                        same = false;

                    if (current != 0xFFFFFFFF)
                        blank = false;
                }

                if (same)
                    return state::SAME;

                return blank ? state::BLANK : state::DIFFERENT;
            }

            bool is_blank(uint32_t offset, int size)
            {
                for (int i = 0; i < size; i += 4)
                    if (cart_bus::read32(offset + i) != 0xFFFFFFFF)
                        return false;

                return true;
            }

            void add_to_checksum(checksum &result, const uint32_t *data, int size)
            {
                for (int i = 0; i < size / 4; ++i)
                {
                    result.sum += data[i];
                    result.sum_of_sums += result.sum;
                }
            }

            checksum get_checksum(uint32_t offset, int size)
            {
                checksum result;

                for (int i = 0; i < size / 4; ++i)
                {
                    result.sum += cart_bus::read32(offset + i * 4);
                    result.sum_of_sums += result.sum;
                }

                return result;
            }
        }
    }
}

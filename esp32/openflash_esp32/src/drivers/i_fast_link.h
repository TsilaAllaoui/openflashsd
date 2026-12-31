#ifndef I_FAST_LINK_H
#define I_FAST_LINK_H

#include <cstddef>
#include <cstdint>

namespace openflash
{
    namespace esp32
    {
        class i_fast_link
        {
        public:
            virtual ~i_fast_link() = default;

            // Both give the cable back to the UART afterwards.
            virtual void receive(uint32_t *words, size_t count, unsigned clock_khz) = 0;
            virtual void send(const uint32_t *words, size_t count, unsigned clock_khz) = 0;
        };
    }
}

#endif // I_FAST_LINK_H

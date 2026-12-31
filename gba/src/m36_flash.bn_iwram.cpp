#include "m36_flash.h"

#include "cart_bus.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            constexpr flash_chip_info chip = {16 * 1024 * 1024, 128 * 1024, 1024 * 1024};

            // 127 blocks of 128 KiB, then 4 blocks of 32 KiB.
            constexpr uint32_t small_blocks_start = 0xFE0000;

            constexpr uint16_t manufacturer_id = 0x0020;
            constexpr uint16_t device_id = 0x88C4;

            constexpr uint16_t command_erase = 0x20;
            constexpr uint16_t command_clear_status = 0x50;
            constexpr uint16_t command_unlock = 0x60;
            constexpr uint16_t command_read_id = 0x90;
            constexpr uint16_t command_confirm = 0xD0;
            constexpr uint16_t command_write_buffer = 0xE8;
            constexpr uint16_t command_read_array = 0xFF;

            constexpr uint16_t status_ready = 0x80;
            constexpr uint16_t status_errors = 0x3A; // Erase, program, voltage, protection

            // Half-words in one write. The chip needs the same time for both, so the large one is
            // twice as fast. On some cartridges its upper half lands on the lower half, while the
            // chip reports success. program() then fails and the block needs the small one.
            constexpr int large_buffer = 32;
            constexpr int small_buffer = 16;

            constexpr int window_words = large_buffer;
            constexpr uint32_t window_size = window_words * 2;

            constexpr int max_status_reads = 200'000; // About 0.2 s, a write takes less than 1 ms

            int buffer_words = large_buffer;
            flash_error last_error;

            // The data for program(), found by its address on the cartridge.
            struct source
            {
                uint32_t start;
                uint32_t end;
                const uint16_t *data;

                bool contains(uint32_t offset) const
                {
                    return offset >= start && offset < end;
                }

                const uint16_t *at(uint32_t offset) const
                {
                    return data + (offset - start) / 2;
                }
            };

            BN_CODE_IWRAM void read_array(uint32_t offset);
            BN_CODE_IWRAM uint16_t wait_ready(uint32_t offset);
            BN_CODE_IWRAM bool unlock(uint32_t offset);
            BN_CODE_IWRAM bool is_weak_window(uint32_t window);
            BN_CODE_IWRAM bool write_buffer(uint32_t offset, const uint16_t *data, int words);
            BN_CODE_IWRAM bool write_window(uint32_t window, const source &wanted);
            BN_CODE_IWRAM bool repair_word(uint32_t offset, uint16_t wanted);
            BN_CODE_IWRAM bool finish_part(uint32_t part, const source &wanted);

            // Each 1 MiB bank has its own mode, so the offset matters.
            void read_array(uint32_t offset)
            {
                cart_bus::write(offset, command_read_array);
                cart_bus::settle();
            }

            // Returns the final status, or 0 when the chip never becomes ready.
            uint16_t wait_ready(uint32_t offset)
            {
                for (int i = 0; i < max_status_reads; ++i)
                {
                    const uint16_t status = cart_bus::read(offset);

                    if (status == status_ready || ((status & status_ready) && (status & status_errors)))
                        return status;
                }

                return 0;
            }

            // Every block is write-protected after power-on.
            bool unlock(uint32_t offset)
            {
                cart_bus::write(offset, command_clear_status);
                cart_bus::write(offset, command_unlock);
                cart_bus::write(offset, command_confirm);

                const uint16_t status = wait_ready(offset);

                if (status != status_ready)
                {
                    last_error = {offset, status, 0, 0};
                    cart_bus::write(offset, command_clear_status);
                }

                read_array(offset);
                return status == status_ready;
            }

            // Large writes often fail in these windows of 64 bytes.
            bool is_weak_window(uint32_t window)
            {
                const uint32_t suffix = window & 0xFFFF;

                if (suffix == 0x7FC0 || suffix == 0xBFC0 || suffix == 0xFDC0 || suffix == 0xFEC0 || suffix == 0xFFC0)
                    return true;

                return window >= 0xFF8000
                       && (suffix == 0xDFC0 || suffix == 0xEFC0 || suffix == 0xF7C0 || suffix == 0xFBC0);
            }

            // False only when the chip stops answering. A reported error is not final: program()
            // looks at the data itself afterwards. Leaves the bank in status mode.
            bool write_buffer(uint32_t offset, const uint16_t *data, int words)
            {
                cart_bus::write(offset, command_clear_status);
                cart_bus::write(offset, command_write_buffer);

                uint16_t status = wait_ready(offset);

                if (status == status_ready)
                {
                    cart_bus::write(offset, static_cast<uint16_t>(words - 1));

                    for (int i = 0; i < words; ++i)
                        cart_bus::write(offset + i * 2, data[i]);

                    cart_bus::write(offset, command_confirm);
                    status = wait_ready(offset);
                }

                if (status != status_ready)
                {
                    last_error = {offset, status, 0, 0};
                    cart_bus::write(offset, command_clear_status);
                }

                return status != 0;
            }

            // Always writes whole buffers. Words outside the data are 0xFFFF, which changes nothing.
            bool write_window(uint32_t window, const source &wanted)
            {
                const bool weak = is_weak_window(window);
                const bool complete = window >= wanted.start && window + window_size <= wanted.end;
                const int words = weak ? small_buffer : buffer_words;
                const uint16_t *data = complete ? wanted.at(window) : nullptr;
                uint16_t copy[window_words];

                if (weak || !complete)
                {
                    for (int i = 0; i < window_words; ++i)
                    {
                        const uint32_t offset = window + i * 2;
                        copy[i] = wanted.contains(offset) ? *wanted.at(offset) : 0xFFFF;
                    }

                    // The last word of each half is the one that gets lost. Write half of its bits
                    // here, finish_part() does the rest.
                    if (weak)
                    {
                        copy[small_buffer - 1] |= 0x00FF;
                        copy[window_words - 1] |= 0x00FF;
                    }

                    data = copy;
                }

                for (int first = 0; first < window_words; first += words)
                {
                    bool blank = true;

                    for (int i = 0; i < words && blank; ++i)
                        blank = data[first + i] == 0xFFFF;

                    if (!blank && !write_buffer(window + first * 2, data + first, words))
                        return false;
                }

                return true;
            }

            // Clears the missing bits in two halves, which works where a direct write does not.
            bool repair_word(uint32_t offset, uint16_t wanted)
            {
                const uint16_t steps[2] = {static_cast<uint16_t>(wanted | 0x00FF),
                                           static_cast<uint16_t>(wanted | 0xFF00)};

                for (const uint16_t &step : steps)
                {
                    const uint16_t current = cart_bus::read(offset);

                    // Programming can only clear bits, setting one needs an erase.
                    if ((current & wanted) != wanted)
                        return false;

                    if ((current & step) == current)
                        continue;

                    const bool answered = write_buffer(offset, &step, 1);
                    read_array(offset);

                    if (!answered)
                        return false;
                }

                return cart_bus::read(offset) == wanted;
            }

            // Checks 32 bytes and writes again what is missing. False when only an erase can help.
            bool finish_part(uint32_t part, const source &wanted)
            {
                uint16_t missing[small_buffer];
                int missing_count = 0;

                for (int i = 0; i < small_buffer; ++i)
                {
                    const uint32_t offset = part + i * 2;
                    missing[i] = 0xFFFF;

                    if (!wanted.contains(offset))
                        continue;

                    const uint16_t value = *wanted.at(offset);
                    const uint16_t current = cart_bus::read(offset);

                    if (current == value)
                        continue;

                    // Programming can only clear bits, setting one needs an erase.
                    if ((current & value) != value)
                    {
                        last_error = {offset, last_error.status, value, current};
                        return false;
                    }

                    missing[i] = value;
                    ++missing_count;
                }

                if (missing_count == 0)
                    return true;

                // Most of the write is missing, so repeat it at once. Single words come after it.
                if (missing_count > 1)
                {
                    uint16_t copy[small_buffer];

                    for (int i = 0; i < small_buffer; ++i)
                        copy[i] = missing[i];

                    copy[small_buffer - 1] |= 0x00FF;
                    const bool answered = write_buffer(part, copy, small_buffer);
                    read_array(part);

                    if (!answered)
                        return false;
                }

                for (int i = 0; i < small_buffer; ++i)
                {
                    const uint32_t offset = part + i * 2;

                    if (missing[i] != 0xFFFF && !repair_word(offset, missing[i]))
                    {
                        last_error = {offset, last_error.status, missing[i], cart_bus::read(offset)};
                        return false;
                    }
                }

                return true;
            }
        }

        const flash_chip_info &m36_flash::info() const
        {
            return chip;
        }

        flash_block m36_flash::find_block(uint32_t offset) const
        {
            const uint32_t size = offset < small_blocks_start ? 128 * 1024 : 32 * 1024;
            const uint32_t start = offset & ~(size - 1);
            return {start, start + size};
        }

        bool m36_flash::detect()
        {
            buffer_words = large_buffer;
            const cart_bus::slow_access slow;
            read_array(0);
            const uint16_t first = cart_bus::read(0);
            const uint16_t second = cart_bus::read(2);

            cart_bus::write(0, command_clear_status);
            cart_bus::write(0, command_read_id);
            cart_bus::settle();
            const uint16_t manufacturer = cart_bus::read(0);
            const uint16_t device = cart_bus::read(2);
            read_array(0);

            // The ID must appear and go away again, or it is just what the ROM contains.
            return manufacturer == manufacturer_id && device == device_id
                   && (first != manufacturer || second != device) && cart_bus::read(0) == first
                   && cart_bus::read(2) == second;
        }

        uint32_t m36_flash::map(uint32_t offset)
        {
            return offset;
        }

        bool m36_flash::start_erase(uint32_t offset)
        {
            const cart_bus::slow_access slow;
            const uint32_t block = find_block(offset).start;

            if (!unlock(block))
                return false;

            cart_bus::write(block, command_clear_status);
            cart_bus::write(block, command_erase);
            cart_bus::write(block, command_confirm);

            // The status may be read at once, and must not still say "ready" from before.
            cart_bus::settle();
            return true;
        }

        erase_status m36_flash::get_erase_status(uint32_t offset)
        {
            const cart_bus::slow_access slow;
            const uint32_t block = find_block(offset).start;
            const uint16_t status = cart_bus::read(block);

            if (!(status & status_ready))
                return erase_status::BUSY;

            const bool failed = status & status_errors;

            if (failed)
            {
                last_error = {block, status, 0, 0};
                cart_bus::write(block, command_clear_status);
            }

            read_array(block);
            return failed ? erase_status::FAILED : erase_status::DONE;
        }

        bool m36_flash::program(uint32_t offset, const uint32_t *data, int size)
        {
            const cart_bus::slow_access slow;
            const source wanted = {offset, offset + size, reinterpret_cast<const uint16_t *>(data)};
            last_error = {offset, status_ready, 0, 0};

            if (!unlock(offset))
                return false;

            bool success = true;

            for (uint32_t window = offset & ~(window_size - 1); window < wanted.end && success; window += window_size)
                success = write_window(window, wanted);

            read_array(offset);

            constexpr uint32_t part_size = small_buffer * 2;

            for (uint32_t part = offset & ~(part_size - 1); part < wanted.end && success; part += part_size)
                success = finish_part(part, wanted);

            return success;
        }

        void m36_flash::use_safe_writes()
        {
            buffer_words = small_buffer;
        }

        const flash_error &m36_flash::get_last_error() const
        {
            return last_error;
        }
    }
}

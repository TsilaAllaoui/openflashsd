#include "s29_flash.h"

#include "cart_bus.h"
#include "cart_layout.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            using cart_layout::bank_size;
            using cart_layout::block_size;
            using cart_layout::sector_size;

            // The chip cannot be read in one part while it writes another one, so games cannot save in it.
            constexpr flash_chip_info chip = {cart_layout::chip_size, 0, 0};

            constexpr uint16_t id[4] = {0x0001, 0x227E, 0x2228, 0x2201};
            constexpr uint32_t id_offsets[4] = {0, 2, 0x1C, 0x1E};

            constexpr uint32_t command_offset_1 = 0xAAA;
            constexpr uint32_t command_offset_2 = 0x554;

            constexpr uint16_t command_write_buffer = 0x25;
            constexpr uint16_t command_confirm_write = 0x29;
            constexpr uint16_t command_confirm_erase = 0x30;
            constexpr uint16_t command_read_status = 0x70;
            constexpr uint16_t command_clear_status = 0x71;
            constexpr uint16_t command_erase = 0x80;
            constexpr uint16_t command_read_id = 0x90;
            constexpr uint16_t command_reset = 0xF0;

            constexpr uint16_t status_ready = 0x80;
            constexpr uint16_t status_errors = 0x3A; // Erase, program, aborted write, protection

            // Bytes in one write. The chip takes 512, some cartridges only work with fewer.
            constexpr uint32_t large_buffer = 512;
            constexpr uint32_t small_buffer = 256;

            constexpr int max_status_reads = 100'000; // More than 0.1 s, a write takes less than 1 ms

            // Writes to this ROM address also select the FRAM bank. The chip ignores 0 and 1 as commands.
            constexpr uint32_t fram_selector = 0x01000000;
            constexpr uint32_t fram_bank_size = 64 * 1024;

            // Mapper registers, as offsets in the save memory.
            constexpr uint32_t mapper_bank = 2;
            constexpr uint32_t mapper_start = 3;
            constexpr uint32_t mapper_size = 4;
            constexpr uint32_t mapper_other = 5;
            constexpr uint8_t mapper_enable = 0x40;
            constexpr uint8_t mapper_lock = 0x80;

            uint32_t buffer_size = large_buffer;
            uint32_t current_bank = 0;
            bool locked = false;
            flash_error last_error;

            BN_CODE_IWRAM void command(uint16_t value);
            BN_CODE_IWRAM void reset(bool after_error);
            BN_CODE_IWRAM uint16_t read_status(uint32_t rom_offset);
            BN_CODE_IWRAM bool write_buffer(uint32_t rom_offset, const uint16_t *data, int words);
            BN_CODE_IWRAM void select_fram_bank(uint16_t bank);
            BN_CODE_IWRAM void select_bank(uint32_t bank);
            BN_CODE_IWRAM uint32_t get_block_sum(int block);

            void command(uint16_t value)
            {
                cart_bus::write(command_offset_1, 0xAA);
                cart_bus::write(command_offset_2, 0x55);
                cart_bus::write(command_offset_1, value);
            }

            void reset(bool after_error)
            {
                if (after_error)
                {
                    cart_bus::write(command_offset_1, command_clear_status);
                    command(command_reset); // Ends an aborted write
                }

                cart_bus::write(0, command_reset);
                cart_bus::settle();
            }

            uint16_t read_status(uint32_t rom_offset)
            {
                cart_bus::write(command_offset_1, command_read_status);
                return cart_bus::read(rom_offset);
            }

            // Fills a part of one line of 512 bytes. False when the chip reports an error.
            bool write_buffer(uint32_t rom_offset, const uint16_t *data, int words)
            {
                const uint32_t sector = rom_offset & ~(sector_size - 1);

                {
                    // Any other access to the cartridge in here would end the write.
                    const cart_bus::no_interrupts guard;
                    cart_bus::write(command_offset_1, 0xAA);
                    cart_bus::write(command_offset_2, 0x55);
                    cart_bus::write(sector, command_write_buffer);
                    cart_bus::write(sector, static_cast<uint16_t>(words - 1));

                    for (int i = 0; i < words; ++i)
                        cart_bus::write(rom_offset + i * 2, data[i]);

                    cart_bus::write(sector, command_confirm_write);
                }

                uint16_t status = 0;

                for (int i = 0; i < max_status_reads && !(status & status_ready); ++i)
                    status = read_status(rom_offset);

                last_error.status = status;
                const bool success = (status & status_ready) && !(status & status_errors);
                reset(!success);
                return success;
            }

            void select_fram_bank(uint16_t bank)
            {
                cart_bus::write(fram_selector, bank);
                cart_bus::write(fram_selector, bank);
            }

            // Shows 32 MiB from the start of a bank.
            void select_bank(uint32_t bank)
            {
                if (bank == current_bank || locked)
                    return;

                // The registers write through to the selected FRAM bank, always the first one here.
                select_fram_bank(0);
                cart_bus::write_save(mapper_other, 0);
                cart_bus::write_save(mapper_bank, static_cast<uint8_t>(bank << 4));
                cart_bus::write_save(mapper_start, mapper_enable);
                cart_bus::write_save(mapper_size, 0);
                cart_bus::settle();
                current_bank = bank;
            }

            uint32_t get_block_sum(int block)
            {
                const uint32_t start = block * block_size;
                uint32_t sum = 0;

                for (uint32_t i = 0; i < cart_layout::sample_size; i += 4)
                    sum = sum * 31 + cart_bus::read32(start + i);

                return sum;
            }
        }

        const flash_chip_info &s29_flash::info() const
        {
            return chip;
        }

        flash_block s29_flash::find_block(uint32_t offset) const
        {
            const uint32_t start = offset & ~(sector_size - 1);
            return {start, start + sector_size};
        }

        bool s29_flash::detect()
        {
            buffer_size = large_buffer;
            const cart_bus::slow_access slow;
            uint16_t before[4];
            bool found = true;
            bool changed = false;
            bool same_after = true;

            reset(false);

            for (int i = 0; i < 4; ++i)
                before[i] = cart_bus::read(id_offsets[i]);

            command(command_read_id);
            cart_bus::settle();

            for (int i = 0; i < 4; ++i)
            {
                const uint16_t value = cart_bus::read(id_offsets[i]);
                found = found && value == id[i];
                changed = changed || value != before[i];
            }

            reset(false);

            for (int i = 0; i < 4; ++i)
                same_after = same_after && cart_bus::read(id_offsets[i]) == before[i];

            // The ID must appear and go away again, or it is just what the ROM contains.
            return found && changed && same_after;
        }

        uint32_t s29_flash::map(uint32_t offset)
        {
            if (offset / bank_size != current_bank)
            {
                const cart_bus::slow_access slow;
                select_bank(offset / bank_size);
            }

            return offset % bank_size;
        }

        bool s29_flash::start_erase(uint32_t offset)
        {
            const uint32_t rom_offset = map(offset) & ~(sector_size - 1);
            last_error = {offset, 0, 0, 0};

            if (offset / bank_size != current_bank)
                return false;

            const cart_bus::slow_access slow;
            reset(false);
            cart_bus::write(command_offset_1, command_clear_status);
            reset(false);
            command(command_erase);
            cart_bus::write(command_offset_1, 0xAA);
            cart_bus::write(command_offset_2, 0x55);
            cart_bus::write(rom_offset, command_confirm_erase);

            // The status may be read at once, and must not still say "ready" from before.
            cart_bus::settle();
            return true;
        }

        erase_status s29_flash::get_erase_status(uint32_t offset)
        {
            const cart_bus::slow_access slow;
            const uint16_t status = read_status(offset % bank_size);

            if (!(status & status_ready))
                return erase_status::BUSY;

            const bool failed = status & status_errors;

            if (failed)
                last_error = {offset, status, 0, 0};

            reset(failed);
            return failed ? erase_status::FAILED : erase_status::DONE;
        }

        bool s29_flash::program(uint32_t offset, const uint32_t *data, int size)
        {
            const uint32_t rom_offset = map(offset);
            const auto *source = reinterpret_cast<const uint16_t *>(data);
            last_error = {offset, 0, 0, 0};

            if (offset / bank_size != current_bank)
                return false;

            const cart_bus::slow_access slow;

            for (uint32_t done = 0; done < static_cast<uint32_t>(size);)
            {
                const uint32_t start = rom_offset + done;
                const uint32_t line_left = buffer_size - start % buffer_size;
                const uint32_t left = size - done;
                const int words = static_cast<int>((left < line_left ? left : line_left) / 2);
                bool blank = true;

                for (int i = 0; i < words && blank; ++i)
                    blank = source[i] == 0xFFFF;

                last_error.offset = offset + done;

                if (!blank && !write_buffer(start, source, words))
                    return false;

                for (int i = 0; i < words; ++i)
                {
                    const uint16_t actual = cart_bus::read(start + i * 2);

                    if (actual != source[i])
                    {
                        last_error = {offset + done + i * 2, last_error.status, source[i], actual};
                        return false;
                    }
                }

                source += words;
                done += words * 2;
            }

            return true;
        }

        void s29_flash::use_safe_writes()
        {
            buffer_size = small_buffer;
        }

        const flash_error &s29_flash::get_last_error() const
        {
            return last_error;
        }

        bool s29_flash::open()
        {
            if (locked)
                return false;

            const cart_bus::slow_access slow;
            uint32_t sums[cart_layout::blocks_per_bank];
            reset(false);

            for (int i = 0; i < cart_layout::blocks_per_bank; ++i)
                sums[i] = get_block_sum(i);

            const uint32_t owner = cart_bus::read32(cart_layout::owner_log_offset);

            // Without a working mapper, every bank looks like the first one.
            for (uint32_t bank = 1; bank < cart_layout::chip_size / bank_size; ++bank)
            {
                select_bank(bank);
                bool same = owner == cart_bus::read32(cart_layout::owner_log_offset);

                for (int i = 0; i < cart_layout::blocks_per_bank && same; ++i)
                    same = sums[i] == get_block_sum(i);

                if (same)
                    return false;
            }

            select_bank(0);
            return true;
        }

        bool s29_flash::lock(const uint8_t *bytes)
        {
            const cart_bus::slow_access slow;
            reset(false);
            select_fram_bank(0);

            // When it is locked already, all these are just writes to the FRAM.
            cart_bus::write_save(mapper_other, 0);
            cart_bus::write_save(mapper_bank, 0);
            cart_bus::write_save(mapper_start, mapper_enable);
            cart_bus::write_save(mapper_size, 0);
            cart_bus::write_save(mapper_start, mapper_enable | mapper_lock);
            cart_bus::settle();
            current_bank = 0;
            locked = true;

            cart_bus::write_save(mapper_bank, bytes[0]);
            cart_bus::write_save(mapper_size, bytes[2]);
            cart_bus::write_save(mapper_other, bytes[3]);
            cart_bus::write_save(mapper_start, bytes[1]);

            bool success = true;

            for (uint32_t i = 0; i < 4; ++i)
                success = success && cart_bus::read_save(mapper_bank + i) == bytes[i];

            return success;
        }

        bool s29_flash::is_locked() const
        {
            return locked;
        }

        void s29_flash::read_fram(uint32_t offset, uint8_t *data, int size)
        {
            const cart_bus::slow_access slow;

            for (int i = 0; i < size; ++i, ++offset)
            {
                if (i == 0 || offset % fram_bank_size == 0)
                    select_fram_bank(static_cast<uint16_t>(offset / fram_bank_size));

                data[i] = cart_bus::read_save(offset % fram_bank_size);
            }

            select_fram_bank(0);
        }

        void s29_flash::write_fram(uint32_t offset, const uint8_t *data, int size)
        {
            // Before that, bytes 2 to 5 would move the mapper.
            if (!locked)
                return;

            const cart_bus::slow_access slow;

            for (int i = 0; i < size; ++i, ++offset)
            {
                if (i == 0 || offset % fram_bank_size == 0)
                    select_fram_bank(static_cast<uint16_t>(offset / fram_bank_size));

                cart_bus::write_save(offset % fram_bank_size, data[i]);
            }

            select_fram_bank(0);
        }
    }
}

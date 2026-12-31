#include "cart_reader.h"

#include <cstring>

#include "bn_common.h"

namespace openflash
{
    namespace gba
    {
        namespace cart_reader
        {
            namespace
            {
                constexpr uint32_t smallest_rom_size = 64 * 1024;
                constexpr uint32_t flash_bank_size = 64 * 1024;
                constexpr int eeprom_block_size = 8;

                const auto *const rom = reinterpret_cast<const volatile uint16_t *>(0x08000000);
                auto *const save_memory = reinterpret_cast<volatile uint8_t *>(0x0E000000);

                volatile uint16_t &wait_control = *reinterpret_cast<volatile uint16_t *>(0x04000204);
                volatile uint16_t &interrupts_enabled = *reinterpret_cast<volatile uint16_t *>(0x04000208);

                // Save chips need the slowest access timing.
                class slow_save_access
                {
                private:
                    uint16_t _old_wait_control;

                public:
                    slow_save_access() :
                        _old_wait_control(wait_control)
                    {
                        // SRAM/flash: 8 cycles. EEPROM (wait state 2): 8 cycles, first and next.
                        wait_control = static_cast<uint16_t>((_old_wait_control & ~0x0400) | 0x0303);
                    }

                    ~slow_save_access()
                    {
                        wait_control = _old_wait_control;
                    }
                };

                // Code running from the cartridge cannot access save memory, so these run from RAM.
                BN_CODE_EWRAM __attribute__((noinline)) void
                read_save_memory(uint32_t offset, uint8_t *output, int size)
                {
                    for (int i = 0; i < size; ++i)
                        output[i] = save_memory[offset + i];
                }

                BN_CODE_EWRAM __attribute__((noinline)) void send_flash_command(uint8_t command)
                {
                    save_memory[0x5555] = 0xAA;
                    save_memory[0x2AAA] = 0x55;
                    save_memory[0x5555] = command;
                }

                BN_CODE_EWRAM __attribute__((noinline)) void write_save_memory(uint32_t offset, uint8_t value)
                {
                    save_memory[offset] = value;
                }

                void select_flash_bank(uint8_t bank)
                {
                    send_flash_command(0xB0);
                    write_save_memory(0, bank);
                }

                // Flash chips need about 20 ms to enter or leave identification mode.
                void wait_for_flash()
                {
                    for (int i = 0; i < 40000; ++i)
                    {
                        // The register is volatile, so the compiler has to keep this loop.
                        [[maybe_unused]] const uint16_t value = wait_control;
                    }
                }

                void dma_copy(const volatile void *source, volatile void *destination, int half_words)
                {
                    *reinterpret_cast<const volatile void *volatile *>(0x040000D4) = source;
                    *reinterpret_cast<volatile void *volatile *>(0x040000D8) = destination;
                    *reinterpret_cast<volatile uint32_t *>(0x040000DC) = 0x80000000u
                                                                         | static_cast<uint32_t>(half_words);
                    BN_BARRIER;
                }

                // EEPROM is a serial chip: each half-word carries one bit.
                void read_eeprom_block(int block, int address_bits, uint8_t *output)
                {
                    auto *eeprom = reinterpret_cast<volatile uint16_t *>(0x0DFFFF00);
                    alignas(4) uint16_t bits[68];
                    int count = 0;

                    bits[count++] = 1;
                    bits[count++] = 1;

                    for (int bit = address_bits - 1; bit >= 0; --bit)
                        bits[count++] = static_cast<uint16_t>((block >> bit) & 1);

                    bits[count++] = 0;
                    BN_BARRIER;

                    const uint16_t old_interrupts = interrupts_enabled;
                    interrupts_enabled = 0;
                    dma_copy(bits, eeprom, count);
                    dma_copy(eeprom, bits, 68);
                    interrupts_enabled = old_interrupts;

                    // The first 4 bits are padding.
                    for (int i = 0; i < eeprom_block_size; ++i)
                    {
                        uint8_t value = 0;

                        for (int bit = 0; bit < 8; ++bit)
                            value = static_cast<uint8_t>((value << 1) | (bits[4 + i * 8 + bit] & 1));

                        output[i] = value;
                    }
                }

                // First four letters of EEPROM_V, SRAM_V and FLASH_V as little-endian words.
                // Runs from fast RAM because it goes through the whole ROM. Returns end if not found.
                BN_CODE_IWRAM __attribute__((noinline)) uint32_t find_library_start(uint32_t offset, uint32_t end)
                {
                    const auto *word = reinterpret_cast<const volatile uint32_t *>(0x08000000 + offset);

                    for (; offset < end; offset += 4)
                    {
                        const uint32_t value = *word++;

                        if (value == 0x52504545 || value == 0x4D415253 || value == 0x53414C46)
                            return offset;
                    }

                    return end;
                }

                // The library name is followed by its version, such as SRAM_V113.
                // The length comes from the array size because Butano links without strlen.
                template <int size>
                bool is_library(const char *text, const char (&name)[size])
                {
                    constexpr int length = size - 1;
                    return std::memcmp(text, name, length) == 0 && text[length] >= '0' && text[length] <= '9';
                }
            }

            void read_rom(uint32_t offset, uint8_t *output, int size)
            {
                const volatile uint16_t *source = rom + offset / 2;

                for (int i = 0; i < size; i += 2)
                {
                    const uint16_t value = *source++;
                    output[i] = static_cast<uint8_t>(value & 0xFF);
                    output[i + 1] = static_cast<uint8_t>(value >> 8);
                }
            }

            const uint8_t *rom_data(uint32_t offset)
            {
                return reinterpret_cast<const uint8_t *>(0x08000000 + offset);
            }

            uint32_t find_rom_size()
            {
                for (uint32_t size = smallest_rom_size; size < max_rom_size; size *= 2)
                {
                    const uint32_t start = size / 2;
                    bool empty = true;
                    bool repeated = true;

                    for (uint32_t i = 0; i < 512 && (empty || repeated); ++i)
                    {
                        const uint16_t value = rom[start + i];

                        // With no chip answering, the bus still holds the address that was asked for.
                        if (value != static_cast<uint16_t>(start + i))
                            empty = false;

                        // Smaller chips start again from the beginning.
                        if (value != rom[i])
                            repeated = false;
                    }

                    if (empty || repeated)
                        return size;
                }

                return max_rom_size;
            }

            bn::optional<save_type> find_save_type(uint32_t start, uint32_t end)
            {
                for (uint32_t offset = find_library_start(start, end); offset < end && offset + 12 <= max_rom_size;
                     offset = find_library_start(offset + 4, end))
                {
                    char text[12];
                    read_rom(offset, reinterpret_cast<uint8_t *>(text), sizeof(text));

                    if (is_library(text, "EEPROM_V"))
                        return save_type::EEPROM_8K;

                    // SRAM_F_V is the same library for FRAM chips, which are read the same way.
                    if (is_library(text, "SRAM_V") || is_library(text, "SRAM_F_V"))
                        return save_type::SRAM_32K;

                    if (is_library(text, "FLASH1M_V"))
                        return save_type::FLASH_128K;

                    if (is_library(text, "FLASH_V") || is_library(text, "FLASH512_V"))
                        return save_type::FLASH_64K;
                }

                return bn::nullopt;
            }

            save_type find_eeprom_type()
            {
                // Read with the long addresses of the 8 KiB chip. A 512-byte chip only sees the first
                // 6 of the 14 address bits, so each group of 256 blocks returns the same data.
                const slow_save_access slow_access;

                for (int group = 0; group < 1024; group += 256)
                {
                    uint8_t first[eeprom_block_size];
                    read_eeprom_block(group, 14, first);

                    for (int block = group + 1; block < group + 256; ++block)
                    {
                        uint8_t current[eeprom_block_size];
                        read_eeprom_block(block, 14, current);

                        if (std::memcmp(first, current, sizeof(first)) != 0)
                            return save_type::EEPROM_8K;
                    }
                }

                return save_type::EEPROM_512B;
            }

            save_chip find_flash_chip()
            {
                const slow_save_access slow_access;
                uint8_t old_5555;
                uint8_t old_2aaa;
                uint8_t new_5555;
                uint8_t new_2aaa;

                read_save_memory(0x5555, &old_5555, 1);
                read_save_memory(0x2AAA, &old_2aaa, 1);

                // Ask for the chip ID. A flash chip treats this as a command and keeps its data.
                send_flash_command(0x90);
                wait_for_flash();

                read_save_memory(0x5555, &new_5555, 1);
                read_save_memory(0x2AAA, &new_2aaa, 1);

                if (new_5555 == 0x90 && new_2aaa == 0x55)
                {
                    // The command was stored as data, so this is SRAM. Put the saved game back.
                    write_save_memory(0x5555, old_5555);
                    write_save_memory(0x2AAA, old_2aaa);
                    return save_chip::SRAM;
                }

                uint8_t id[2];
                uint8_t data[2];

                read_save_memory(0, id, 2);
                send_flash_command(0xF0);
                wait_for_flash();
                read_save_memory(0, data, 2);

                return std::memcmp(id, data, sizeof(id)) == 0 ? save_chip::MISSING : save_chip::FLASH;
            }

            uint32_t save_size(save_type type)
            {
                switch (type)
                {
                    case save_type::EEPROM_512B:
                        return 512;

                    case save_type::EEPROM_8K:
                        return 8 * 1024;

                    case save_type::SRAM_32K:
                    case save_type::FRAM_32K:
                        return 32 * 1024;

                    case save_type::FLASH_64K:
                        return 64 * 1024;

                    case save_type::FLASH_128K:
                        return 128 * 1024;

                    default:
                        return 0;
                }
            }

            void read_save(save_type type, uint32_t offset, uint8_t *output, int size)
            {
                const slow_save_access slow_access;

                if (type == save_type::EEPROM_512B || type == save_type::EEPROM_8K)
                {
                    const int address_bits = type == save_type::EEPROM_8K ? 14 : 6;

                    for (int i = 0; i < size; i += eeprom_block_size)
                        read_eeprom_block(static_cast<int>(offset + i) / eeprom_block_size, address_bits, output + i);
                }
                else if (type == save_type::FLASH_128K)
                {
                    // Only 64 KiB is visible at a time.
                    while (size > 0)
                    {
                        const uint32_t bank_offset = offset % flash_bank_size;
                        const int available = static_cast<int>(flash_bank_size - bank_offset);
                        const int part = size < available ? size : available;

                        select_flash_bank(static_cast<uint8_t>(offset / flash_bank_size));
                        read_save_memory(bank_offset, output, part);

                        offset += part;
                        output += part;
                        size -= part;
                    }

                    select_flash_bank(0);
                }
                else
                {
                    read_save_memory(offset, output, size);
                }
            }
        }
    }
}

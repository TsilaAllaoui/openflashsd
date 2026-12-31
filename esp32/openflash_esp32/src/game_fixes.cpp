#include "game_fixes.h"

#include <Arduino.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

#include <gbasave/streaming.h>

namespace openflash
{
    namespace esp32
    {
        namespace
        {
            // The start code of a game is near its beginning. The windows overlap, because code
            // reads constants up to 1 KiB after it.
            constexpr uint32_t search_size = 256 * 1024;
            constexpr uint32_t window_size = 8 * 1024;
            constexpr uint32_t window_step = 7 * 1024;

            constexpr uint32_t interrupt_enable = 0x04000200;
            constexpr uint32_t game_pak_interrupt = 0x2000;

            // Games that are too fast for this cartridge, all revision 0. The same ones as in GBABR.
            // libgbasave knows such changes for thousands of games, but they make a game slower, so
            // only games that are known to need them are listed. Add a game code to extend it.
            constexpr const char *wait_state_games[] = {"ACRE", "ACRP", "AWAE"};

            struct window
            {
                const uint8_t *data;
                uint32_t start;
                uint32_t size;
                uint32_t own_size; // Without the part that the next window has too

                uint32_t word(uint32_t position) const
                {
                    uint32_t value;
                    std::memcpy(&value, data + position, sizeof(value));
                    return value;
                }

                uint16_t half_word(uint32_t position) const
                {
                    return static_cast<uint16_t>(data[position] | (data[position + 1] << 8));
                }

                // Position of the constant that a Thumb instruction loads, false for other instructions.
                bool find_constant(uint32_t position, uint32_t &constant) const
                {
                    const uint16_t code = half_word(position);

                    if ((code & 0xF800) != 0x4800)
                        return false;

                    // start is a multiple of 4.
                    constant = ((position + 4) & ~3u) + (code & 0xFF) * 4;
                    return constant + 4 <= size;
                }
            };

            // Calls check for each window until it returns true. False when the file cannot be read.
            template <typename Check>
            bool search(i_filesystem &filesystem, uint32_t file_size, uint8_t *buffer, const Check &check)
            {
                const uint32_t end = std::min(file_size, search_size) & ~3u;

                for (uint32_t start = 0; start < end; start += window_step)
                {
                    const uint32_t size = std::min(window_size, end - start);

                    if (!filesystem.read_file(start, buffer, size))
                        return false;

                    if (check(window{buffer, start, size, std::min(window_step, size)}))
                        return true;
                }

                return true;
            }

            // "tst r, #0x2000; bne here": the game stops forever on an interrupt of the cartridge.
            bool stops_on_interrupt(const window &part)
            {
                for (uint32_t i = 0; i < part.own_size && i + 8 <= part.size; i += 4)
                {
                    const uint32_t code = part.word(i);
                    const uint32_t operation = (code >> 21) & 15;
                    const uint32_t rotation = ((code >> 8) & 15) * 2;
                    const uint32_t value = code & 0xFF;
                    const uint32_t constant = rotation ? (value >> rotation) | (value << (32 - rotation)) : value;

                    if ((code & 0x0E100000) == 0x02100000 && (operation == 0 || operation == 8)
                        && constant == game_pak_interrupt && part.word(i + 4) == 0x1AFFFFFE)
                        return true;
                }

                return false;
            }

            // The constant that a game writes to the interrupt enable register, when it contains the
            // interrupt of the cartridge. Follows the registers of the few instructions in between.
            bool find_enabled_interrupts(const window &part, uint32_t &offset, uint32_t &value)
            {
                struct content
                {
                    bool known;
                    bool constant;
                    uint32_t value;
                    uint32_t offset;
                };

                for (uint32_t i = 0; i < part.own_size && i + 2 <= part.size; i += 2)
                {
                    uint32_t position = 0;

                    if (!part.find_constant(i, position) || part.word(position) != interrupt_enable)
                        continue;

                    const int base = (part.half_word(i) >> 8) & 7;
                    content registers[8] = {};
                    registers[base] = {true, false, interrupt_enable, 0};

                    for (uint32_t j = i + 2; j <= i + 18 && j + 2 <= part.size; j += 2)
                    {
                        const uint16_t code = part.half_word(j);
                        content &high_target = registers[(code >> 8) & 7];
                        const content &source = registers[(code >> 3) & 7];
                        content &target = registers[code & 7];

                        if (part.find_constant(j, position)) // ldr
                            high_target = {true, true, part.word(position), part.start + position};
                        else if ((code & 0xF800) == 0x2000) // mov
                            high_target = {true, false, static_cast<uint32_t>(code & 0xFF), 0};
                        else if ((code & 0xFFC0) == 0x1C00) // add 0
                            target = source;
                        else if ((code & 0xFE00) == 0x1C00) // add 1 to 7
                            target = {};
                        else if ((code & 0xFFC0) == 0x8000 && ((code >> 3) & 7) == base && target.known // strh
                                 && target.constant && (target.value & game_pak_interrupt))
                        {
                            offset = target.offset;
                            value = target.value;
                            return true;
                        }
                    }
                }

                return false;
            }
        }

        bool game_fixes::find(i_filesystem &filesystem, uint32_t file_size, const uint8_t *header)
        {
            _changes.clear();

            const std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[window_size]);
            const std::unique_ptr<SfwCompatPlan> plan(new (std::nothrow) SfwCompatPlan());

            if (!buffer || !plan)
                return false;

            for (const char *code : wait_state_games)
            {
                const uint8_t game[5] = {header[0xAC], header[0xAD], header[0xAE], header[0xAF], header[0xBC]};

                if (std::memcmp(game, code, sizeof(game)) != 0 // The end of the text is revision 0
                    || !gbasave_superfw_waitcnt_lookup(plan.get(), game) || plan->overflow)
                    continue;

                for (int i = 0; i < plan->op_count; ++i)
                    if (plan->op[i].offset < file_size && plan->op[i].len <= file_size - plan->op[i].offset)
                        _changes.push_back({plan->op[i].offset,
                                            {plan->op[i].bytes, plan->op[i].bytes + plan->op[i].len}});

                Serial.println("Game fix: slower cartridge access");
            }

            bool stops = false;

            if (!search(filesystem,
                        file_size,
                        buffer.get(),
                        [&stops](const window &part) { return stops = stops_on_interrupt(part); }))
                return false;

            if (!stops)
                return true;

            uint32_t offset = 0;
            uint32_t value = 0;
            int uses = 0;

            if (!search(filesystem,
                        file_size,
                        buffer.get(),
                        [&offset, &value](const window &part) { return find_enabled_interrupts(part, offset, value); }))
                return false;

            // Other code may need the same constant, then it must stay.
            if (offset != 0
                && !search(filesystem,
                           file_size,
                           buffer.get(),
                           [offset, &uses](const window &part)
                           {
                               uint32_t position = 0;

                               for (uint32_t i = 0; i < part.own_size && i + 2 <= part.size; i += 2)
                                   uses += part.find_constant(i, position) && part.start + position == offset;

                               return false;
                           }))
                return false;

            if (uses != 1)
            {
                Serial.println("Game fix: this game may stop on an interrupt of the cartridge, no fix found");
                return true;
            }

            value &= ~game_pak_interrupt;
            const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
            _changes.push_back({offset, {bytes, bytes + sizeof(value)}});
            Serial.println("Game fix: interrupt of the cartridge disabled");
            return true;
        }

        void game_fixes::apply(uint32_t offset, uint8_t *data, uint32_t size) const
        {
            for (const auto &change : _changes)
                for (uint32_t i = 0; i < change.bytes.size(); ++i)
                    if (change.offset + i >= offset && change.offset + i - offset < size)
                        data[change.offset + i - offset] = change.bytes[i];
        }
    }
}

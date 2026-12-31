#include "save_patcher.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>
#include <new>

#include "common.h"

namespace openflash
{
    namespace esp32
    {
        namespace
        {
            constexpr uint32_t read_size = 8 * 1024;

            // Checked before each answer to the GBA. It waits 3 seconds, slow cards need below one.
            constexpr uint32_t part_size = 256 * 1024;

            // The FRAM of S29GL01GS cartridges, called fram_dual64_romwrite_bit0 in libgbasave: two banks
            // of 64 KiB, selected by bit 0 of a write to 0x09000000.
            constexpr GbasaveSaveMemoryTarget fram_target = {
                GBASAVE_SAVE_MEMORY_CAP_NONVOLATILE | GBASAVE_SAVE_MEMORY_CAP_BYTE_RW
                    | GBASAVE_SAVE_MEMORY_CAP_SRAM_WINDOW | GBASAVE_SAVE_MEMORY_CAP_BANKED_WINDOW
                    | GBASAVE_SAVE_MEMORY_CAP_DIRECT_SRAM_GAMEPLAY | GBASAVE_SAVE_MEMORY_CAP_EEPROM_TO_RAM
                    | GBASAVE_SAVE_MEMORY_CAP_FLASH512_TO_RAM | GBASAVE_SAVE_MEMORY_CAP_FLASH1M_TO_BANKED_RAM,
                0x20000,
                0x10000,
                0x0E000000,
                0x09000000,
                0,
                GBASAVE_SAVE_MEMORY_TECH_FRAM,
                2,
                GBASAVE_SAVE_MEMORY_SELECTOR_ROM_WRITE_DATA_BITS,
                1,
                0,
                16};

            constexpr uint32_t max_rom_size = 32 * 1024 * 1024;

            // Standard CRC32, half a byte at a time.
            uint32_t update_crc(uint32_t crc, const uint8_t *data, uint32_t size)
            {
                static const uint32_t table[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
                                                   0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                                   0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                                   0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};

                for (uint32_t i = 0; i < size; i++)
                {
                    crc = table[(crc ^ data[i]) & 15] ^ (crc >> 4);
                    crc = table[(crc ^ (data[i] >> 4)) & 15] ^ (crc >> 4);
                }

                return crc;
            }

            int read_rom(void *context, uint32_t offset, uint8_t *data, uint32_t size)
            {
                return static_cast<i_filesystem *>(context)->read_file(offset, data, size);
            }
        }

        // Too large for the stack.
        struct save_patcher::analysis
        {
            uint32_t file_size;
            uint32_t offset;
            uint32_t crc;
            int known_result;
            GbasaveExactRomPlan known;
            GbasaveSavePlanStream scan;
            uint8_t header[rom_header_size];
            uint8_t buffer[read_size];
        };

        struct save_patcher::patch
        {
            GbasaveNorPreparedPatch prepared;
            uint8_t code[GBASAVE_NOR_PATCH_MAX_PAYLOAD_BYTES];
        };

        struct save_patcher::fram_patch
        {
            GbasaveSaveMemoryPatchPlan plan;
        };

        save_patcher::save_patcher(i_filesystem &filesystem) :
            _filesystem(filesystem)
        {
        }

        save_patcher::~save_patcher() = default;

        void save_patcher::reset()
        {
            _state = state::IDLE;
            _analysis.reset();
            _patch.reset();
            _fram_patch.reset();
        }

        save_patcher::state save_patcher::check(uint32_t file_size, const GbasaveNorSaveTarget &target, uint16_t buttons)
        {
            const bool same_target = target.capacity_bytes == _target.capacity_bytes
                                     && target.erase_block_bytes == _target.erase_block_bytes
                                     && target.rww_bank_bytes == _target.rww_bank_bytes && buttons == _buttons;

            if (_state != state::IDLE && (!same_target || _fram))
                reset();

            if (_state == state::IDLE)
            {
                _target = target;
                _buttons = buttons;
                _fram = false;
                start_check(file_size);
            }

            return continue_check(file_size);
        }

        save_patcher::state save_patcher::check_fram(uint32_t file_size)
        {
            if (_state != state::IDLE && !_fram)
                reset();

            if (_state == state::IDLE)
            {
                _fram = true;
                start_check(file_size);
            }

            return continue_check(file_size);
        }

        save_patcher::state save_patcher::start_check(uint32_t file_size)
        {
            _analysis.reset(new (std::nothrow) analysis());

            if (!_analysis || file_size < rom_header_size)
                return _state = state::UNSUPPORTED;

            if (!_filesystem.read_file(0, _analysis->header, rom_header_size))
                return _state = state::READ_ERROR;

            GbasaveRandomAccessRom rom = {&_filesystem, file_size, read_rom};
            _analysis->file_size = file_size;
            _analysis->crc = 0xFFFFFFFF;
            _analysis->known_result = gbasave_exact_rom_plan_lookup(&rom,
                                                                    _analysis->header,
                                                                    rom_header_size,
                                                                    _analysis->buffer,
                                                                    read_size,
                                                                    &_analysis->known);
            gbasave_save_plan_stream_begin(&_analysis->scan, file_size, SFW_SCAN_ALL);
            return _state = state::CHECKING;
        }

        save_patcher::state save_patcher::continue_check(uint32_t file_size)
        {
            if (_state != state::CHECKING)
                return _state;

            const uint32_t end = std::min(file_size, _analysis->offset + part_size);

            while (_analysis->offset < end)
            {
                const uint32_t size = std::min(read_size, end - _analysis->offset);

                if (!_filesystem.read_file(_analysis->offset, _analysis->buffer, size)
                    || !gbasave_save_plan_stream_feed(&_analysis->scan, _analysis->offset, _analysis->buffer, size))
                    return _state = state::READ_ERROR;

                _analysis->crc = update_crc(_analysis->crc, _analysis->buffer, size);
                _analysis->offset += size;
            }

            if (_analysis->offset == file_size)
            {
                _state = finish_check();
                _analysis.reset();
            }

            return _state;
        }

        save_patcher::state save_patcher::finish_check()
        {
            bool usable = gbasave_save_plan_stream_finish(&_analysis->scan);
            const auto &scan = *gbasave_save_plan_stream_plan(&_analysis->scan);

            if (_analysis->known_result == GBASAVE_EXACT_ROM_PLAN_IO_ERROR)
                return state::READ_ERROR;

            // These only miss what saving in the flash chip needs. The FRAM does not need it.
            if (!_fram && _analysis->known_result == GBASAVE_EXACT_ROM_PLAN_BLOCKED)
            {
                Serial.println("Save patch: this game is known not to work");
                return state::UNSUPPORTED;
            }

            // The database only compares samples. A changed game can match them, but not the CRC.
            const uint32_t crc = ~_analysis->crc;
            const bool known = _analysis->known_result == GBASAVE_EXACT_ROM_PLAN_READY
                               && _analysis->known.full_crc32 == crc;

            const bool known_save = known && _analysis->known.save_type != SFW_SAVE_NONE;

            if (!known_save && !usable && scan.save_type == SFW_SAVE_NONE && (known || scan.save_guess == 0))
            {
                if (!known && should_save())
                {
                    Serial.println("Save patch: not possible, this game should save, but no save code was found");
                    return state::UNSUPPORTED;
                }

                Serial.println("Save patch: this game does not save");
                return state::NO_SAVE;
            }

            if (_fram)
            {
                if (!known_save && !usable && scan.save_type == SFW_SAVE_FLASH1024K)
                {
                    const int result = complete_flash1m();

                    if (result < 0)
                        return state::READ_ERROR;

                    usable = result > 0;
                }

                return prepare_fram(known_save ? _analysis->known.save_plan : scan,
                                    _analysis->file_size,
                                    known ? "known game" : "unknown game");
            }

            _patch.reset(new (std::nothrow) patch());
            int result = GBASAVE_NOR_PREPARE_UNSUPPORTED;

            if (_patch && known)
                result = gbasave_nor_prepare_from_exact(&_analysis->known,
                                                        &_target,
                                                        _buttons,
                                                        _patch->code,
                                                        sizeof(_patch->code),
                                                        &_patch->prepared);
            else if (_patch)
                result = gbasave_nor_prepare_from_stream(&_analysis->scan,
                                                         _analysis->header,
                                                         rom_header_size,
                                                         crc,
                                                         &_target,
                                                         _buttons,
                                                         _patch->code,
                                                         sizeof(_patch->code),
                                                         &_patch->prepared);

            char text[128];
            const char *source = known ? "known game" : "unknown game";

            if (result != GBASAVE_NOR_PREPARE_READY)
            {
                _patch.reset();
                snprintf(text, sizeof(text), "Save patch: not possible, %s, save type %s", source, sfw_save_type_name(scan.save_type));
                Serial.println(text);
                return state::UNSUPPORTED;
            }

            const auto &plan = _patch->prepared.patch_plan;
            snprintf(text,
                     sizeof(text),
                     "Save patch: %s, save type %s, code at %06lX, saves at %06lX",
                     source,
                     sfw_save_type_name(plan.save_type),
                     static_cast<unsigned long>(plan.payload_offset),
                     static_cast<unsigned long>(plan.storage[0]));
            Serial.println(text);
            return state::READY;
        }

        // Changed games keep the header of the original.
        bool save_patcher::should_save()
        {
            const uint8_t *header = _analysis->header;
            const uint8_t game[5] = {header[0xAC], header[0xAD], header[0xAE], header[0xAF], header[0xBC]};
            auto &plan = _analysis->known.save_plan;
            return gbasave_superfw_save_plan_lookup(&plan, _analysis->file_size, game) && plan.save_type != SFW_SAVE_NONE;
        }

        // Game hacks built with a newer compiler have other save code than the original games.
        int save_patcher::complete_flash1m()
        {
            std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[GBASAVE_FLASH1M_SCRATCH_BYTES]);

            if (!buffer)
            {
                Serial.println("Save patch: not enough memory to search the save code");
                return 0;
            }

            const GbasaveRandomAccessRom rom = {&_filesystem, _analysis->file_size, read_rom};
            return gbasave_save_plan_complete_flash1m(&_analysis->scan.plan,
                                                      &rom,
                                                      buffer.get(),
                                                      GBASAVE_FLASH1M_SCRATCH_BYTES);
        }

        save_patcher::state save_patcher::prepare_fram(const SfwSavePlan &found, uint32_t file_size, const char *source)
        {
            uint32_t blank_offset = 0;
            bool blank_found = false;

            // Avoid a game window of twice the size, only for a few bytes after the end of the game.
            if (gbasave_save_memory_patch_trailing_ff_probe_needed(&found, file_size, max_rom_size))
            {
                const uint32_t size = gbasave_save_memory_banked_runtime_size();
                blank_found = find_blank_space(found, file_size, size, blank_offset)
                              || (&found == &_analysis->known.save_plan && find_known_space(size, blank_offset));
            }

            _fram_patch.reset(new (std::nothrow) fram_patch());
            const char *problem = nullptr;

            if (!_fram_patch)
                problem = "not enough memory";
            else if (!sfw_saveplan_usable(&found) || !gbasave_save_plan_offsets_in_bounds(&found, file_size))
                problem = "save code not found";
            else
            {
                const int result = gbasave_save_memory_patch_plan_build(&_fram_patch->plan,
                                                                        &found,
                                                                        &fram_target,
                                                                        file_size,
                                                                        file_size,
                                                                        max_rom_size,
                                                                        blank_found,
                                                                        blank_offset);

                if (result == GBASAVE_SAVE_MEMORY_PLAN_CAPACITY)
                    problem = "no free space in the ROM";
                else if (result != GBASAVE_SAVE_MEMORY_PLAN_OK)
                    problem = "save type not supported";
            }

            char text[128];
            snprintf(text,
                     sizeof(text),
                     "Save patch for FRAM: %s%s, %s, save type %s",
                     problem ? "not possible, " : "ready",
                     problem ? problem : "",
                     source,
                     sfw_save_type_name(found.save_type));
            Serial.println(text);

            if (!problem)
                return state::READY;

            _fram_patch.reset();
            return state::UNSUPPORTED;
        }

        // The last free place in the last 64 KiB of the game that no other change uses.
        bool save_patcher::find_blank_space(const SfwSavePlan &found, uint32_t file_size, uint32_t size, uint32_t &offset)
        {
            constexpr uint32_t search_size = 64 * 1024;
            constexpr uint32_t largest_change = 256; // More than any replaced function
            const uint32_t start = file_size > search_size ? file_size - search_size : 0;
            uint32_t run_end = file_size & ~3u;
            uint32_t run_start = run_end;

            for (uint32_t part_end = run_end; part_end > start;)
            {
                const uint32_t part_start = part_end - start > read_size ? part_end - read_size : start;

                if (!_filesystem.read_file(part_start, _analysis->buffer, part_end - part_start))
                    return false;

                for (uint32_t position = part_end; position > part_start; --position)
                {
                    const uint32_t current = position - 1;
                    bool free = _analysis->buffer[current - part_start] == 0xFF;

                    for (int i = 0; free && i < found.op_count; ++i)
                        free = current < found.op[i].offset || current >= found.op[i].offset + largest_change;

                    if (!free)
                    {
                        run_end = current & ~3u;
                        run_start = run_end;
                        continue;
                    }

                    if (current >= run_end)
                        continue;

                    run_start = current;

                    if (run_start % 4 == 0 && run_end - run_start >= size)
                    {
                        offset = run_start;
                        return true;
                    }
                }

                part_end = part_start;
            }

            return false;
        }

        // The database lists free places inside the known games.
        bool save_patcher::find_known_space(uint32_t size, uint32_t &offset)
        {
            for (uint32_t i = 0; i < _analysis->known.region_count; ++i)
            {
                const auto &region = _analysis->known.region[i];
                const uint32_t start = (region.start + 3) & ~3u;

                if (region.fill != 0xFF || start - region.start + size > region.size)
                    continue;

                if (!_filesystem.read_file(start, _analysis->buffer, size))
                    return false;

                if (std::all_of(_analysis->buffer, _analysis->buffer + size, [](uint8_t value) { return value == 0xFF; }))
                {
                    offset = start;
                    return true;
                }
            }

            return false;
        }

        const GbasaveNorPatchPlan *save_patcher::plan() const
        {
            return _state == state::READY && !_fram ? &_patch->prepared.patch_plan : nullptr;
        }

        const GbasaveSaveMemoryPatchPlan *save_patcher::fram_plan() const
        {
            return _state == state::READY && _fram ? &_fram_patch->plan : nullptr;
        }

        bool save_patcher::apply(uint32_t offset, uint8_t *data, uint32_t size) const
        {
            if (_state == state::READY && _fram)
            {
                gbasave_save_memory_patch_apply_overlay(&_fram_patch->plan, offset, data, size);
                return true;
            }

            return _state != state::READY
                   || gbasave_nor_prepared_patch_apply_overlay(&_patch->prepared, _patch->code, offset, data, size);
        }
    }
}

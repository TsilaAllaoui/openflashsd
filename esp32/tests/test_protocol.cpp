#include <vector>
#include <random>
#include <cstdint>
#include <sstream>
#include <optional>
#include <iostream>
#include <algorithm>

#include "common.h"
#include "fast_link.h"
#include "protocol.h"
#include "utilities.h"
#include "config/config.h"
#include "request_sender.h"
#include "request_handler.h"
#include "save_patcher.h"
#include "mock_filesystem.h"
#include "packet_stream_parser.h"

using namespace openflash;
using namespace openflash::esp32;

namespace
{
    void print_stats(const parser_stats &stats)
    {
        std::stringstream ss;
        ss << std::endl;
        ss << "Garbage bytes:         " << stats.garbage_bytes << std::endl;
        ss << "Invalid versions:          " << stats.invalid_version << std::endl;
        ss << "Invalid lengths:           " << stats.invalid_length << std::endl;
        ss << "CRC failures:              " << stats.crc_errors << std::endl;
        ss << "Valid packets:          " << stats.valid_packets << std::endl;
        std::cout << ss.str() << std::endl;
    }

    bool check_packet(const protocol &packet, command expected_command, uint8_t expected_sequence)
    {
        if (packet.cmd != expected_command)
        {
            std::cout << "Wrong command" << std::endl;
            return false;
        }

        if (packet.sequence_number != expected_sequence)
        {
            std::cout << "Wrong sequence" << std::endl;
            return false;
        }

        return true;
    }

    std::optional<protocol> feed(packet_stream_parser &parser, const std::vector<uint8_t> &bytes)
    {
        std::optional<protocol> result;

        for (uint8_t byte : bytes)
        {
            auto packet = parser.push_packet(byte);

            if (packet)
            {
                if (result)
                {
                    std::cout << "Unexpected second packet" << std::endl;
                    return std::nullopt;
                }

                result = packet;
            }
        }

        return result;
    }

    bool test_normal_packet()
    {
        std::cout << "[TEST] Normal packet" << std::endl;

        request_sender sender;
        packet_stream_parser parser;

        auto bytes = sender.send(command::PING);
        auto expected = deserialize(bytes);

        if (!expected)
            return false;

        auto received = feed(parser, bytes);

        if (!received)
            return false;

        return check_packet(*received, command::PING, expected->sequence_number);
    }

    bool test_garbage_before_packet()
    {
        std::cout << "[TEST] Garbage before packet" << std::endl;

        request_sender sender;
        packet_stream_parser parser;

        std::vector<uint8_t> stream = {0x12, 0x77, 0xAB, 0x91, 0x00};

        auto packet_bytes = sender.send(command::PING);
        auto expected = deserialize(packet_bytes);

        if (!expected)
            return false;

        stream.insert(stream.end(), packet_bytes.begin(), packet_bytes.end());

        auto received = feed(parser, stream);

        if (!received)
            return false;

        return check_packet(*received, command::PING, expected->sequence_number);
    }

    bool test_corrupted_packet()
    {
        std::cout << "[TEST] CRC corruption" << std::endl;

        request_sender sender;
        packet_stream_parser parser;

        auto bytes = sender.send(command::PING);

        if (bytes.size() < 5)
            return false;

        bytes[3] ^= 0x40;

        auto received = feed(parser, bytes);

        if (received)
        {
            std::cout << "Corrupted packet was accepted" << std::endl;
            return false;
        }

        return true;
    }

    bool test_incomplete_packet()
    {
        std::cout << "[TEST] Incomplete packet" << std::endl;

        request_sender sender;
        packet_stream_parser parser;

        auto bytes = sender.send(command::PING);

        if (bytes.size() < 4)
            return false;

        std::optional<protocol> result;

        for (size_t index = 0; index < 4; ++index)
        {
            result = parser.push_packet(bytes[index]);

            if (result)
            {
                std::cout << "Parser returned packet too early" << std::endl;
                return false;
            }
        }

        for (size_t index = 4; index < bytes.size(); ++index)
        {
            auto packet = parser.push_packet(bytes[index]);

            if (packet)
                result = packet;
        }

        return result.has_value();
    }

    bool test_back_to_back_packets()
    {
        std::cout << "[TEST] Back-to-back packets" << std::endl;

        request_sender sender;
        packet_stream_parser parser;

        auto packet1 = sender.send(command::PING);
        auto packet2 = sender.send(command::PING);

        auto expected1 = deserialize(packet1);
        auto expected2 = deserialize(packet2);

        if (!expected1 || !expected2)
            return false;

        std::vector<uint8_t> stream;

        stream.insert(stream.end(), packet1.begin(), packet1.end());

        stream.insert(stream.end(), packet2.begin(), packet2.end());

        std::vector<protocol> received_packets;

        for (uint8_t byte : stream)
        {
            auto packet = parser.push_packet(byte);

            if (packet)
                received_packets.emplace_back(*packet);
        }

        if (received_packets.size() != 2)
        {
            std::cout << "Expected 2 packets, received " << received_packets.size() << std::endl;

            return false;
        }

        return received_packets[0].sequence_number == expected1->sequence_number
               && received_packets[1].sequence_number == expected2->sequence_number;
    }

    bool test_random_stream()
    {
        std::cout << "[TEST] Random stream stress test" << std::endl;

        constexpr int iterations = 10000;

        request_sender sender;
        packet_stream_parser parser;

        std::mt19937 random(12345);
        std::uniform_int_distribution<int> random_byte(0, 255);
        std::uniform_int_distribution<int> action(0, 99);
        std::uniform_int_distribution<int> garbage_count(0, 20);

        int expected_valid_packets = 0;
        int received_valid_packets = 0;

        for (int iteration = 0; iteration < iterations; ++iteration)
        {
            int current_action = action(random);

            if (current_action < 60)
            {
                int count = garbage_count(random);

                for (int index = 0; index < count; ++index)
                {
                    uint8_t byte = static_cast<uint8_t>(random_byte(random));

                    auto packet = parser.push_packet(byte);

                    if (packet)
                    {
                        std::cout << "Unexpected packet inside random garbage" << std::endl;

                        return false;
                    }
                }
            }
            else if (current_action < 90)
            {
                auto bytes = sender.send(command::PING);

                expected_valid_packets++;

                for (uint8_t byte : bytes)
                {
                    auto packet = parser.push_packet(byte);

                    if (packet)
                    {
                        received_valid_packets++;

                        if (packet->cmd != command::PING)
                            return false;
                    }
                }
            }
            else
            {
                auto bytes = sender.send(command::PING);

                if (bytes.size() > 4)
                    bytes[3] ^= 0x80;

                for (uint8_t byte : bytes)
                {
                    auto packet = parser.push_packet(byte);

                    if (packet)
                    {
                        std::cout << "Corrupted packet accepted" << std::endl;

                        return false;
                    }
                }
            }
        }

        print_stats(parser.stats());

        if (received_valid_packets != expected_valid_packets)
        {
            std::cout << "Expected valid packets: " << expected_valid_packets << std::endl;

            std::cout << "Received valid packets: " << received_valid_packets << std::endl;

            return false;
        }

        std::cout << "Accepted " << received_valid_packets << " valid packets" << std::endl;

        return true;
    }
}

bool test_nested_resynchronization()
{
    request_sender sender;
    packet_stream_parser parser;

    auto real_packet = sender.send(command::PING);

    std::vector<uint8_t> stream = {magic_0,
                                   magic_1,
                                   current_protocol_version,
                                   0x55,
                                   static_cast<uint8_t>(command::PING),
                                   static_cast<uint8_t>(real_packet.size() & 0xFF),
                                   static_cast<uint8_t>((real_packet.size() >> 8) & 0xFF)};

    stream.insert(stream.end(), real_packet.begin(), real_packet.end());

    stream.emplace_back(0x00);
    stream.emplace_back(0x00);

    std::optional<protocol> recovered;

    for (uint8_t byte : stream)
    {
        auto packet = parser.push_packet(byte);

        if (packet)
            recovered = packet;
    }

    if (!recovered)
    {
        std::cout << "Failed to recover nested packet" << std::endl;

        return false;
    }

    if (recovered->cmd != command::PING)
    {
        std::cout << "Recovered wrong command" << std::endl;

        return false;
    }

    std::cout << "Nested packet recovered successfully" << std::endl;

    return true;
}

bool test_ping_round_trip()
{
    std::cout << "[TEST] Complete PING round trip" << std::endl;

    request_sender gba_manager;

    packet_stream_parser esp32_parser;
    mock_filesystem fs;
    request_handler esp32_handler(fs);

    packet_stream_parser gba_parser;

    // gba creates PING.
    auto request_bytes = gba_manager.send(command::PING);

    if (request_bytes.empty())
        return false;

    // simulated gba -> esp32 wire
    std::optional<protocol> request;

    for (uint8_t byte : request_bytes)
    {
        auto packet = esp32_parser.push_packet(byte);

        if (packet)
            request = packet;
    }

    if (!request)
    {
        std::cout << "ESP32 did not receive request" << std::endl;
        return false;
    }
    // esp32 handles request
    auto responses = esp32_handler.handle(*request);

    // esp32 serializes response
    auto response_bytes = serialize(responses.back());

    if (response_bytes.empty())
        return false;

    // simulated esp32 -> gba wire
    std::optional<protocol> received_response;

    for (uint8_t byte : response_bytes)
    {
        auto packet = gba_parser.push_packet(byte);

        if (packet)
            received_response = packet;
    }

    if (!received_response)
    {
        std::cout << "GBA did not receive response" << std::endl;
        return false;
    }

    // validate response
    if (received_response->sequence_number != request->sequence_number)
    {
        std::cout << "Sequence mismatch" << std::endl;
        return false;
    }

    if (received_response->cmd != command::PING)
    {
        std::cout << "Wrong response command" << std::endl;
        return false;
    }

    if (received_response->payload.size() != 1)
    {
        std::cout << "Wrong PING response payload" << std::endl;
        return false;
    }

    auto response_status = static_cast<status>(received_response->payload[0]);

    if (response_status != status::OK)
    {
        std::cout << "PING response is not OK" << std::endl;
        return false;
    }

    std::cout << "PING -> PONG OK, sequence=" << static_cast<int>(received_response->sequence_number) << std::endl;

    return true;
}

bool test_pings_round_trips_with_timeout()
{
    std::cout << "[TEST] Complete multiples PINGs round trips with timeout" << std::endl;

    request_sender gba_manager;

    packet_stream_parser esp32_parser;
    mock_filesystem fs;
    request_handler esp32_handler(fs);

    packet_stream_parser gba_parser;

    // gba creates PING.
    std::vector<std::vector<uint8_t>> requests_bytes_list = {gba_manager.send(command::PING),
                                                             gba_manager.send(command::PING),
                                                             gba_manager.send(command::PING)};

    // suppose first request is sent and it succeed and got responded correctly
    // then second request got timeout so it fail and got ignored
    // then third request is sent and it succeed and got responded correctly
    for (size_t i = 0; i < requests_bytes_list.size(); i++)
    {
        auto request_bytes = requests_bytes_list[i];
        if (request_bytes.empty())
            return false;

        // simulated gba -> esp32 wire
        std::optional<protocol> request;

        int byte_counter = 0;
        for (uint8_t byte : request_bytes)
        {
            byte_counter++;

            // simulate timeout on second request 5th byte
            if (i == 1 && byte_counter == 4)
            {
                esp32_parser.reset();
            }
            else
            {
                auto packet = esp32_parser.push_packet(byte);

                if (packet)
                    request = packet;
            }
        }

        if (!request)
        {
            std::cout << "PING -> PONG KO: ESP32 did not receive request! Timeout occurent on request n°" << i + 1
                      << std::endl;
            continue;
        }

        // esp32 handles request
        auto responses = esp32_handler.handle(*request);

        // esp32 serializes response
        auto response_bytes = serialize(responses.back());

        if (response_bytes.empty())
            return false;

        // simulated esp32 -> gba wire
        std::optional<protocol> received_response;

        for (uint8_t byte : response_bytes)
        {
            auto packet = gba_parser.push_packet(byte);

            if (packet)
                received_response = packet;
        }

        if (!received_response)
        {
            std::cout << "PING -> PONG KO: GBA did not receive response for request n°" << i + 1 << std::endl;
            continue;
        }

        // validate response
        if (received_response->sequence_number != request->sequence_number)
        {
            std::cout << "PING -> PONG KO: Sequence mismatch for request n°" << i + 1 << std::endl;
            continue;
        }

        if (received_response->cmd != command::PING)
        {
            std::cout << "PING -> PONG KO: Wrong response command for request n°" << i + 1 << std::endl;
            continue;
        }

        if (received_response->payload.size() != 1)
        {
            std::cout << "PING -> PONG KO: Wrong PING response payload for request n°" << i + 1 << std::endl;
            continue;
        }

        auto response_status = static_cast<status>(received_response->payload[0]);

        if (response_status != status::OK)
            std::cout << "PING -> PONG KO: PING response is not OK for request n°" << i + 1 << std::endl;

        std::cout << "PING -> PONG OK, sequence=" << static_cast<int>(received_response->sequence_number) << std::endl;
    }

    return true;
}

std::string file_type_to_string(const file_type &type)
{
    if (type == file_type::FOLDER)
        return "FOLDER";
    else if (type == file_type::GBA_FILE)
        return "GBA_FILE";
    else if (type == file_type::NORMAL_FILE)
        return "FILE";
    else if (type == file_type::SAVE_FILE)
        return "SAVE_FILE";
    return "UNKNOWN";
}

bool test_non_consummed_file_list()
{
    std::cout << "[TEST] File listing with non consummed list" << std::endl;

    request_sender sender;
    packet_stream_parser parser;
    mock_filesystem fs;
    request_handler esp32_handler(fs);

    config.max_payload_size = 128;

    std::vector<uint8_t> requested_path = {1, 0, '/'};

    auto bytes = sender.send(command::LIST_FILES, requested_path);
    auto expected = deserialize(bytes);

    if (!expected)
        return false;

    auto received = feed(parser, bytes);

    if (!received)
        return false;

    if (!check_packet(*received, command::LIST_FILES, expected->sequence_number))
        return false;

    std::vector<file_entry> expected_files;
    fs.list_directory("/", expected_files);

    std::vector<file_entry> files;
    auto responses = esp32_handler.handle(*received);

    if (responses.empty())
        return false;

    for (size_t response_index = 0; response_index < responses.size(); response_index++)
    {
        const auto &response_protocol = responses[response_index];

        if (serialize(response_protocol).empty())
            return false;

        size_t offset = 0;
        uint8_t response_status = 0;
        uint16_t payload_size = 0;
        uint16_t file_count = 0;

        if (offset >= response_protocol.payload.size())
            return false;

        response_status = response_protocol.payload[offset++];

        if (!read_u16(response_protocol.payload, offset, payload_size))
            return false;

        if (!read_u16(response_protocol.payload, offset, file_count))
            return false;

        const auto expected_status = response_index + 1 == responses.size() ? status::OK : status::NOT_FINISHED_YET;

        if (response_status != static_cast<uint8_t>(expected_status))
            return false;

        // The last packet ends with the number of files in the whole folder.
        const bool last_packet = response_index + 1 == responses.size();

        if (payload_size != response_protocol.payload.size() - (last_packet ? 7 : 5)
            || response_protocol.payload.size() > config.max_payload_size)
            return false;

        for (uint16_t i = 0; i < file_count; i++)
        {
            file_entry file;
            uint8_t type = 0;

            if (offset >= response_protocol.payload.size())
                return false;

            type = response_protocol.payload[offset++];

            file.type = static_cast<file_type>(type);

            if (!read_u32(response_protocol.payload, offset, file.size))
                return false;

            if (!read_string(response_protocol.payload, offset, file.path))
                return false;

            files.emplace_back(file);
        }

        uint16_t total = 0;

        if (last_packet && (!read_u16(response_protocol.payload, offset, total) || total != expected_files.size()))
            return false;

        if (offset != response_protocol.payload.size())
            return false;
    }

    if (files.size() != expected_files.size())
    {
        std::cout << "Expected " << expected_files.size() << " files, received " << files.size() << std::endl;
        return false;
    }

    std::cout << "Received " << files.size() << " files in " << responses.size() << " packets" << std::endl;
    return true;
}

bool test_rom_info()
{
    std::cout << "[TEST] ROM header lookup" << std::endl;

    mock_filesystem fs;
    request_handler handler(fs);

    protocol request;
    request.protocol_version = current_protocol_version;
    request.sequence_number = 42;
    request.cmd = command::GET_ROM_INFO;

    auto reply_for = [&](const std::string &path)
    {
        request.payload.clear();
        append_string(request.payload, path);
        return handler.handle(request);
    };

    auto found = reply_for("/test.gba");

    if (found.size() != 1 || !check_packet(found[0], command::GET_ROM_INFO, 42))
        return false;

    const auto &payload = found[0].payload;

    if (payload.size() != 1 + rom_header_size || payload[0] != static_cast<uint8_t>(status::OK))
        return false;

    for (size_t i = 0; i < rom_header_size; i++)
        if (payload[1 + i] != i)
            return false;

    auto missing = reply_for("/missing.gba");

    if (missing.size() != 1 || missing[0].payload != std::vector<uint8_t>{static_cast<uint8_t>(status::NOT_FOUND)})
        return false;

    // Declares a 5-byte path but only carries one byte.
    request.payload = {5, 0, '/'};
    auto malformed = handler.handle(request);

    return malformed.size() == 1
           && malformed[0].payload == std::vector<uint8_t>{static_cast<uint8_t>(status::INVALID_PAYLOAD)};
}

bool test_backup_upload()
{
    std::cout << "[TEST] Backup upload" << std::endl;

    mock_filesystem fs;
    request_handler handler(fs);
    std::string used_path;

    auto send = [&](command cmd, const std::vector<uint8_t> &payload)
    {
        protocol request;
        request.cmd = cmd;
        request.payload = payload;
        auto responses = handler.handle(request);

        if (responses.size() != 1 || responses[0].cmd != cmd || responses[0].payload.empty())
            return status::DEBUG;

        size_t offset = 1;
        if (cmd == command::BEGIN_FILE && responses[0].payload[0] == 0)
            read_string(responses[0].payload, offset, used_path);

        return static_cast<status>(responses[0].payload[0]);
    };

    auto begin = [&](uint32_t size)
    {
        std::vector<uint8_t> payload;
        append_u32(payload, size);
        append_string(payload, "/dump/saves/GAME.sav");
        return send(command::BEGIN_FILE, payload);
    };

    auto write = [&](uint32_t offset, const std::vector<uint8_t> &data)
    {
        std::vector<uint8_t> payload;
        append_u32(payload, offset);
        payload.insert(payload.end(), data.begin(), data.end());
        return send(command::WRITE_FILE, payload);
    };

    const std::vector<uint8_t> expected = {1, 2, 3, 4, 5};

    // Nothing started yet.
    if (write(0, {1}) != status::ERROR || send(command::END_FILE, {}) != status::ERROR)
        return false;

    // Complete upload with every request sent twice, as after a lost reply.
    if (begin(5) != status::OK || begin(5) != status::OK || used_path != "/dump/saves/GAME.sav")
        return false;
    if (write(0, {1, 2, 3}) != status::OK || write(0, {1, 2, 3}) != status::OK)
        return false;
    if (write(4, {5}) != status::INVALID_PAYLOAD || write(3, {4, 5, 6}) != status::INVALID_PAYLOAD)
        return false;
    if (fs.exists("/dump/saves/GAME.sav") || write(3, {4, 5}) != status::OK)
        return false;
    if (send(command::END_FILE, {}) != status::OK || send(command::END_FILE, {}) != status::OK)
        return false;
    if (fs.files.size() != 1 || fs.files["/dump/saves/GAME.sav"] != expected)
        return false;

    // A second backup gets a new name, and cancelling it leaves only the first one.
    if (begin(5) != status::OK || used_path != "/dump/saves/GAME_2.sav" || write(0, {9}) != status::OK)
        return false;
    if (send(command::END_FILE, {}) != status::ERROR)
        return false;
    if (fs.files.size() != 1 || fs.files["/dump/saves/GAME.sav"] != expected)
        return false;

    // Full card: the partial file is removed.
    fs.free_space = 2;
    if (begin(5) != status::OK || write(0, {1, 2, 3}) != status::ERROR)
        return false;

    return send(command::END_FILE, {}) == status::ERROR && fs.files.size() == 1;
}

bool test_fast_blocks()
{
    std::cout << "[TEST] Fast backup blocks" << std::endl;

    // Plays the GBA: sends the data as words followed by their CRC, damaged on request.
    struct fake_link : i_fast_link
    {
        std::vector<uint8_t> data;
        bool damaged = false;
        int blocks = 0;

        void receive(uint32_t *words, size_t count, unsigned) override
        {
            uint32_t crc = fast_crc_start;
            for (size_t i = 0; i + 1 < count; i++)
            {
                words[i] = data[i * 4] | (data[i * 4 + 1] << 8) | (data[i * 4 + 2] << 16)
                           | (static_cast<uint32_t>(data[i * 4 + 3]) << 24);
                crc = update_fast_crc(crc, words[i]);
            }
            words[count - 1] = crc;
            if (damaged)
                words[0] ^= 0x100;
            blocks++;
        }

        void send(const uint32_t *, size_t, unsigned) override
        {
        }
    };

    // Check value of the standard CRC32 for the bytes "12345678".
    if (~update_fast_crc(update_fast_crc(fast_crc_start, 0x34333231), 0x38373635) != 0x9AE0DAAF)
        return false;

    mock_filesystem fs;
    fake_link link;
    request_handler handler(fs, &link);
    request_handler slow_handler(fs);

    auto send = [](request_handler &target, command cmd, const std::vector<uint8_t> &payload)
    {
        protocol request;
        request.cmd = cmd;
        request.payload = payload;
        return static_cast<status>(target.handle(request)[0].payload[0]);
    };

    auto write_fast = [&](uint32_t offset, const std::vector<uint8_t> &data, uint16_t clock = 1000)
    {
        std::vector<uint8_t> payload;
        append_u32(payload, offset);
        append_u16(payload, static_cast<uint16_t>(data.size()));
        append_u16(payload, clock);
        link.data = data;
        return send(handler, command::WRITE_FAST, payload);
    };

    std::vector<uint8_t> begin;
    append_u32(begin, 12);
    append_string(begin, "/dump/roms/GAME.gba");

    if (write_fast(0, {1, 2, 3, 4}) != status::ERROR || send(handler, command::BEGIN_FILE, begin) != status::OK)
        return false;

    // Refused before touching the cable.
    if (write_fast(0, {1, 2, 3}) != status::INVALID_PAYLOAD || write_fast(0, {1, 2, 3, 4}, 0) != status::INVALID_PAYLOAD
        || send(slow_handler, command::WRITE_FAST, {}) != status::INVALID_COMMAND || link.blocks != 0)
        return false;

    link.damaged = true;
    if (write_fast(0, {1, 2, 3, 4, 5, 6, 7, 8}) != status::TRANSFER_ERROR)
        return false;

    link.damaged = false;
    if (write_fast(0, {1, 2, 3, 4, 5, 6, 7, 8}) != status::OK || write_fast(0, {1, 2, 3, 4, 5, 6, 7, 8}) != status::OK)
        return false;

    // The reply got lost and the GBA went back to the UART, whose blocks have another size.
    if (send(handler, command::WRITE_FILE, {0, 0, 0, 0, 1, 2, 3, 4, 5}) != status::OK
        || send(handler, command::WRITE_FILE, {5, 0, 0, 0, 6, 7, 8, 9, 10}) != status::OK
        || send(handler, command::WRITE_FILE, {10, 0, 0, 0, 11, 12}) != status::OK
        || send(handler, command::END_FILE, {}) != status::OK)
        return false;

    return fs.files["/dump/roms/GAME.gba"] == std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
}

bool test_file_download()
{
    std::cout << "[TEST] File download" << std::endl;

    struct fake_link : i_fast_link
    {
        std::vector<uint32_t> sent;

        void receive(uint32_t *, size_t, unsigned) override
        {
        }

        void send(const uint32_t *words, size_t count, unsigned) override
        {
            sent.assign(words, words + count);
        }
    };

    mock_filesystem fs;
    fake_link link;
    request_handler handler(fs, &link);
    fs.files["/GAME.gba"] = {1, 2, 3, 4, 5, 6};

    auto send = [&](command cmd, const std::vector<uint8_t> &payload)
    {
        protocol request;
        request.cmd = cmd;
        request.payload = payload;
        return handler.handle(request)[0].payload;
    };

    auto open = [&](const std::string &path)
    {
        std::vector<uint8_t> payload;
        append_string(payload, path);
        return send(command::OPEN_FILE, payload);
    };

    const std::vector<uint8_t> error = {static_cast<uint8_t>(status::ERROR)};
    const std::vector<uint8_t> invalid = {static_cast<uint8_t>(status::INVALID_PAYLOAD)};

    // Nothing open yet.
    if (send(command::READ_FILE, {0, 0, 0, 0, 4, 0}) != error)
        return false;

    if (open("/missing.gba") != std::vector<uint8_t>{static_cast<uint8_t>(status::NOT_FOUND)}
        || open("/GAME.gba") != std::vector<uint8_t>{0, 6, 0, 0, 0})
        return false;

    // The end of the file is filled up with 0xFF.
    if (send(command::READ_FILE, {0, 0, 0, 0, 4, 0}) != std::vector<uint8_t>{0, 1, 2, 3, 4}
        || send(command::READ_FILE, {4, 0, 0, 0, 4, 0}) != std::vector<uint8_t>{0, 5, 6, 0xFF, 0xFF}
        || send(command::READ_FILE, {6, 0, 0, 0, 4, 0}) != error || send(command::READ_FILE, {0, 0}) != invalid)
        return false;

    // Fast block at 1000 kHz: the data goes over the link and the reply only has the status.
    const uint32_t crc = update_fast_crc(update_fast_crc(fast_crc_start, 0x04030201), 0xFFFF0605);

    if (send(command::READ_FAST, {0, 0, 0, 0, 8, 0, 0xE8, 3}) != std::vector<uint8_t>{0}
        || link.sent != std::vector<uint32_t>{0x04030201, 0xFFFF0605, crc})
        return false;

    // Refused without touching the cable: bad size, bad offset.
    link.sent.clear();
    return send(command::READ_FAST, {0, 0, 0, 0, 3, 0, 0xE8, 3}) == invalid
           && send(command::READ_FAST, {8, 0, 0, 0, 8, 0, 0xE8, 3}) == error && link.sent.empty();
}

bool test_save_patch()
{
    std::cout << "[TEST] Save patch" << std::endl;

    mock_filesystem fs;
    request_handler handler(fs);

    auto send = [&](command cmd, const std::vector<uint8_t> &payload)
    {
        protocol request;
        request.cmd = cmd;
        request.payload = payload;
        return handler.handle(request)[0].payload;
    };

    auto patch = [&](uint32_t bank_size)
    {
        std::vector<uint8_t> payload;
        append_u32(payload, 0x1000000);
        append_u32(payload, 0x20000);
        append_u32(payload, bank_size);
        append_u16(payload, 0x00F9);
        return send(command::PATCH_SAVE, payload);
    };

    auto read = [&](uint32_t offset, uint16_t size)
    {
        std::vector<uint8_t> payload;
        append_u32(payload, offset);
        append_u16(payload, size);
        return send(command::READ_FILE, payload);
    };

    std::vector<uint8_t> path;
    append_string(path, "/GAME.gba");

    // Larger than what is checked before one answer. An empty file has no save code.
    constexpr uint32_t rom_size = 0x50000;
    auto &rom = fs.files["/GAME.gba"];
    rom.assign(rom_size, 0);

    const std::vector<uint8_t> not_finished = {static_cast<uint8_t>(status::NOT_FINISHED_YET)};

    if (patch(0x100000) != std::vector<uint8_t>{static_cast<uint8_t>(status::ERROR)}
        || send(command::OPEN_FILE, path)[0] != 0 || patch(0x100000) != not_finished
        || patch(0x100000) != std::vector<uint8_t>{0, static_cast<uint8_t>(save_patch::NO_SAVE)}
        || send(command::PATCH_SAVE, {1, 2}) != std::vector<uint8_t>{static_cast<uint8_t>(status::INVALID_PAYLOAD)})
        return false;

    // The smallest SRAM game: start instruction, save library name, address of the interrupt handler.
    const std::vector<uint8_t> entry = {0x2E, 0x00, 0x00, 0xEA};
    const std::vector<uint8_t> irq = {0xFC, 0x7F, 0x00, 0x03};
    const std::string library = "SRAM_V113";
    std::copy(entry.begin(), entry.end(), rom.begin());
    std::copy(library.begin(), library.end(), rom.begin() + 0x4000);
    std::copy(irq.begin(), irq.end(), rom.begin() + 0x5000);

    send(command::OPEN_FILE, path);

    // This chip cannot be read while it is written, so the file stays as it is.
    if (patch(0) != not_finished || patch(0) != std::vector<uint8_t>{0, static_cast<uint8_t>(save_patch::UNSUPPORTED)}
        || read(0, 4) != std::vector<uint8_t>{0, 0x2E, 0, 0, 0xEA} || read(rom_size, 4)[0] == 0)
        return false;

    // Another target starts again. A repeated request returns the same result.
    if (patch(0x100000) != not_finished)
        return false;

    const auto reply = patch(0x100000);
    size_t offset = 2;
    uint32_t code_start = 0;
    uint32_t code_size = 0;
    uint32_t area_size = 0;
    uint32_t area = 0;

    if (reply != patch(0x100000) || reply.size() != 19 || reply[0] != 0
        || reply[1] != static_cast<uint8_t>(save_patch::SAVE_WITH_BUTTONS) || !read_u32(reply, offset, code_start)
        || !read_u32(reply, offset, code_size) || !read_u32(reply, offset, area_size) || reply[offset++] != 1
        || !read_u32(reply, offset, area))
        return false;

    // The code comes right after the game, the saves go into another bank.
    if (code_start != rom_size || code_size == 0 || area_size != 0x100000 || area != 0x100000)
        return false;

    const auto start = read(0, 4);
    const auto code = read(code_start - 4, 20);
    const std::vector<uint8_t> new_irq = {0, 0xF4, 0x7F, 0x00, 0x03};

    if (start[0] != 0 || std::equal(entry.begin(), entry.end(), start.begin() + 1) || read(0x5000, 4) != new_irq
        || code[0] != 0 || code[1] != 0 || code[5] != 'G' || code[6] != 'B' || code[7] != 'F'
        || read(code_start + code_size, 4)[0] == 0)
        return false;

    // The file on the card is never changed, and opening it again removes the patch.
    send(command::OPEN_FILE, path);
    return std::equal(entry.begin(), entry.end(), rom.begin()) && read(0, 4)[1] == 0x2E;
}

// Games built with a newer compiler have the same save functions with other instructions, so only
// what they do can identify them. Each function here has just the parts that libgbasave looks for.
bool test_recompiled_save()
{
    std::cout << "[TEST] Save patch for a recompiled game" << std::endl;

    constexpr uint32_t rom_size = 0x20000;
    constexpr uint32_t blank_start = 0x10000;

    mock_filesystem fs;
    auto &rom = fs.files["/GAME.gba"];
    rom.assign(rom_size, 0);
    std::fill(rom.begin() + blank_start, rom.end(), 0xFF);

    auto put = [&](uint32_t offset, const std::vector<uint16_t> &code)
    {
        for (const uint16_t value : code)
        {
            rom[offset++] = static_cast<uint8_t>(value);
            rom[offset++] = static_cast<uint8_t>(value >> 8);
        }
    };

    auto put32 = [&](uint32_t offset, uint32_t value)
    { put(offset, {static_cast<uint16_t>(value), static_cast<uint16_t>(value >> 16)}); };

    auto call = [&](uint32_t from, uint32_t to)
    {
        const uint32_t distance = to - from - 4;
        put(from,
            {static_cast<uint16_t>(0xF000 | (distance >> 12 & 0x7FF)),
             static_cast<uint16_t>(0xF800 | (distance >> 1 & 0x7FF))});
    };

    constexpr uint32_t switch_bank = 0x3000, read_id = 0x3040, read_core = 0x30C0, read = 0x3100;
    constexpr uint32_t verify_core = 0x3180, verify = 0x31C0;
    constexpr uint32_t erase_chip = 0x3240, erase_sector = 0x3280, write_sector = 0x32C0, write_byte = 0x3300;

    // MOVS r0 with the flash commands, then a return. The addresses follow as literals.
    put(switch_bank, {0x20AA, 0x2055, 0x20B0, 0x4770});
    put(read_id, {0xB510, 0x20AA, 0x2055, 0x2090, 0x20F0, 0xBD10});
    // Loops that copy and compare bytes
    put(read_core, {0x7803, 0x700B, 0x3001, 0x3101, 0x4290, 0xD1F9, 0x4770});
    put(verify_core, {0x7803, 0x780C, 0x42A3, 0xD102, 0x3001, 0x4290, 0xD1F8, 0x4770});

    for (const uint32_t function : {read, verify})
    {
        std::vector<uint16_t> code(20, 0x46C0);
        code[0] = 0xB510;
        code[1] = 0x20AA;
        code[2] = 0x2055;
        code[3] = 0x20B0;
        code[19] = 0xBD10;
        put(function, code);
        call(function + 8, switch_bank);
        put32(function + 0x38, (function == read ? read_core : verify_core) + 0x08000001);
    }

    for (const uint32_t function : {erase_chip, erase_sector, write_sector, write_byte})
    {
        std::vector<uint16_t> code(20, 0x46C0);
        code[0] = 0xB510;
        code[19] = 0xBD10;
        put(function, code);
    }

    for (const uint32_t literals : {switch_bank + 0x10, read_id + 0x10, read + 0x30, verify + 0x30})
    {
        put32(literals, 0x0E005555);
        put32(literals + 4, 0x0E002AAA);
    }

    put32(read_id + 0x18, 0x0E000001);

    // The table that names the functions for one chip, and the name of the library.
    const std::string library = "FLASH1M_V103";
    std::copy(library.begin(), library.end(), rom.begin() + 0x5000);
    const std::vector<uint32_t> table = {write_byte + 0x08000001,
                                         write_sector + 0x08000001,
                                         erase_chip + 0x08000001,
                                         erase_sector + 0x08000001,
                                         switch_bank + 0x08000001,
                                         0x08006000,
                                         0x20000,
                                         0x1000,
                                         12 | 32 << 16,
                                         0,
                                         0x00010001,
                                         0x09C2};

    for (size_t i = 0; i < table.size(); ++i)
        put32(0x5100 + i * 4, table[i]);

    auto check = [&](save_patcher &patcher)
    {
        uint32_t size = 0;
        fs.open_file("/GAME.gba", size);
        auto state = patcher.check_fram(size);

        while (state == save_patcher::state::CHECKING)
            state = patcher.check_fram(size);

        return state;
    };

    save_patcher patcher(fs);

    if (check(patcher) != save_patcher::state::READY || patcher.fram_plan()->save_type != SFW_SAVE_FLASH1024K)
        return false;

    const auto &plan = patcher.fram_plan()->save_plan;

    for (const auto &[kind, offset] : std::vector<std::pair<int, uint32_t>>{{SFW_OP_FLASH_READ, read},
                                                                            {SFW_OP_FLASH_ERASE_CHIP, erase_chip},
                                                                            {SFW_OP_FLASH_ERASE_SECTOR, erase_sector},
                                                                            {SFW_OP_FLASH_WRITE_SECTOR, write_sector},
                                                                            {SFW_OP_FLASH_WRITE_BYTE, write_byte},
                                                                            {SFW_OP_FLASH_IDENT, read_id},
                                                                            {SFW_OP_FLASH_VERIFY, verify}})
    {
        const bool found = std::any_of(plan.op,
                                       plan.op + plan.op_count,
                                       [kind = kind, offset = offset](const SfwSaveOp &op)
                                       { return op.kind == kind && op.offset == offset; });

        if (!found)
            return false;
    }

    // An instruction before the assumed start of the read function: patching there would be wrong.
    save_patcher late_start(fs);
    put(read - 2, {0x2503});

    if (check(late_start) != save_patcher::state::UNSUPPORTED)
        return false;

    // Two functions that could be the right one: never guess.
    save_patcher ambiguous(fs);
    put(read - 2, {0});
    std::copy(rom.begin() + read_id, rom.begin() + read_id + 0x20, rom.begin() + 0x3400);
    return check(ambiguous) == save_patcher::state::UNSUPPORTED;
}

bool test_plan_cart(){
    std::cout << "[TEST] Cart plan requests" << std::endl;

    mock_filesystem fs;
    request_handler handler(fs);

    const auto install = static_cast<uint8_t>(cart_action::INSTALL);
    const auto restore = static_cast<uint8_t>(cart_action::RESTORE);
    const auto erase = static_cast<uint8_t>(cart_action::ERASE);
    std::vector<uint8_t> no_path = {restore, 0, 1};
    std::vector<uint8_t> too_long = no_path;
    append_string(no_path, "");
    append_string(too_long, "/backup/cart/cart_0001.ofc");
    too_long.push_back(0);

    // A choice from the screen that is incomplete or too long must never start anything.
    const std::vector<std::vector<uint8_t>> malformed = {
        {},
        {static_cast<uint8_t>(erase + 1)},
        {install},
        {install, 0},
        {erase, 0},
        {erase, 0, 1, 2, 3},
        {erase, 1, 1, 2, 3, 4, 5},
        {restore, 0},
        {restore, 0, 1},
        no_path,
        too_long,
    };

    for (const auto &payload : malformed)
    {
        protocol request;
        request.cmd = command::PLAN_CART;
        request.payload = payload;

        if (handler.handle(request)[0].payload != std::vector<uint8_t>{static_cast<uint8_t>(status::INVALID_PAYLOAD)})
            return false;
    }

    return true;
}

int main()
{
    std::cout << "========== OPENFLASH PROTOCOL TEST ==========" << std::endl;

    bool success = test_normal_packet() && test_garbage_before_packet() && test_corrupted_packet()
                   && test_incomplete_packet() && test_back_to_back_packets() && test_random_stream()
                   && test_nested_resynchronization() && test_ping_round_trip() && test_pings_round_trips_with_timeout()
                   && test_non_consummed_file_list() && test_rom_info() && test_backup_upload()
                   && test_fast_blocks() && test_file_download() && test_save_patch() && test_recompiled_save()
                   && test_plan_cart();

    std::cout << std::endl;

    if (!success)
    {
        std::cout << "========== TEST FAILED ==========" << std::endl;
        return 1;
    }

    std::cout << "========== ALL TESTS PASSED ==========" << std::endl;

    return 0;
}
#include <Arduino.h>

#include "common.h"
#include <libgbasave.h> // Lets Arduino find the library
#include "src/constants.h"
#include "src/drivers/gba_link.h"
#if __has_include("boot_image.h")
#include "boot_image.h"
#endif
#include "src/request_handler.h"
#include "src/terminal.h"
#include "src/packet_stream_parser.h"
#include "src/drivers/sd_filesystem.h"

using namespace openflash::esp32;

// libgbasave needs more than the usual 8 KiB.
SET_LOOP_TASK_STACK_SIZE(24 * 1024);

packet_stream_parser parser;
sd_filesystem filesystem;
gba_fast_link fast_link;
request_handler handler(filesystem, &fast_link);
terminal console(handler.get_cart_manager());

void printProtocol(const protocol &p)
{
    Serial.println(F("========================================"));
    Serial.println(F("           PROTOCOL PACKET              "));
    Serial.println(F("========================================"));

    // Header Info
    Serial.print(F("Protocol Version : "));
    Serial.println(p.protocol_version);
    Serial.print(F("Sequence Number  : "));
    Serial.println(p.sequence_number);
    Serial.print(F("Command (CMD)    : 0x"));
    if (static_cast<uint8_t>(p.cmd) < 16)
        Serial.print('0');
    Serial.println(static_cast<uint8_t>(p.cmd), HEX);

    // Payload Details
    Serial.print(F("Payload Size     : "));
    Serial.print(p.payload.size());
    Serial.println(F(" bytes"));
    Serial.println(F("Payload Data     :"));

    if (p.payload.empty())
    {
        Serial.println(F("  [ Empty ]"));
    }
    else
    {
        Serial.print(F("  "));
        for (size_t i = 0; i < p.payload.size(); ++i)
        {
            // Print hex byte
            Serial.print(F("0x"));
            if (p.payload[i] < 16)
                Serial.print('0');
            Serial.print(p.payload[i], HEX);

            // Format spacing: 8 bytes per line or space-separated
            if (i < p.payload.size() - 1)
            {
                if ((i + 1) % 8 == 0)
                {
                    Serial.print(F("\n  ")); // New line every 8 bytes with indentation
                }
                else
                {
                    Serial.print(F(" ")); // Space between bytes
                }
            }
        }
        Serial.println();
    }
    Serial.println(F("========================================\n"));
}

void setup()
{
    Serial.begin(115200); // USB debug console

    if (!filesystem.begin())
    {
        Serial.println("Failed to initialize SD card");
        while (true)
            delay(1000);
    }

#ifdef OPENFLASH_BOOT_IMAGE
    boot_gba(boot_image, sizeof(boot_image));
#endif
    Serial1.begin(115200, SERIAL_8N1, PIN_SO, PIN_SI);
    pinMode(PIN_SC, INPUT_PULLUP); // Idle level of the fast link clock
    Serial.println("OpenFlash UART ready at 115200");
    Serial.println("Type help for the cartridge commands");
    handler.get_cart_manager().warn_if_open();
}

void loop()
{
    while (Serial.available() > 0)
        console.feed(static_cast<char>(Serial.read()));

    while (Serial1.available() > 0)
    {
        uint8_t byte = static_cast<uint8_t>(Serial1.read());

        auto request = parser.push_packet(byte);

        if (!request)
            continue;

        // Printing every file block would slow the transfer down several times.
        const bool verbose = request->cmd != openflash::command::WRITE_FILE
                             && request->cmd != openflash::command::WRITE_FAST
                             && request->cmd != openflash::command::READ_FILE
                             && request->cmd != openflash::command::READ_FAST
                             && request->cmd != openflash::command::PATCH_SAVE
                             && request->cmd != openflash::command::GET_JOB
                             && request->cmd != openflash::command::PLAN_CART;

        if (verbose)
        {
            Serial.println("Received request:");
            printProtocol(*request);
        }

        auto responses = handler.handle(*request);

        if (verbose)
            Serial.println("Request handled correclty with " + String(responses.size()) + " responses!");

        for (const auto &response : responses)
        {
            if (response.cmd == openflash::command::DEBUG)
            {
                Serial.println("GBA DEBUG: ");
                for (size_t i = 0; i < response.payload.size(); ++i)
                {
                    Serial.print(static_cast<char>(response.payload[i]));
                }
                Serial.println();
                continue;
            }

            auto bytes = serialize(response);

            if (!bytes.empty())
            {
                if (verbose)
                {
                    Serial.println("Response sent to GBA: ");
                    printProtocol(response);
                }

                Serial1.write(bytes.data(), bytes.size());
            }
        }
    }
}

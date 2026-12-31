cmake_minimum_required(VERSION 3.16)

project(openflash_protocol LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Save patches. The same list of sources is in tools/prepare_libgbasave.py.

set(LIBGBASAVE "${CMAKE_CURRENT_SOURCE_DIR}/lib/libgbasave")

if(NOT EXISTS "${LIBGBASAVE}/include/gbasave/streaming.h")
    message(FATAL_ERROR "${LIBGBASAVE} is empty. Run: git submodule update --init --recursive")
endif()

add_library(gbasave_streaming STATIC
    ${LIBGBASAVE}/src/flash_semantic.cpp
    ${LIBGBASAVE}/src/streaming/analyzer.cpp
    ${LIBGBASAVE}/src/streaming/compat_database.cpp
    ${LIBGBASAVE}/src/streaming/exact_plan.cpp
    ${LIBGBASAVE}/src/streaming/nor_layout.cpp
    ${LIBGBASAVE}/src/streaming/nor_patch.cpp
    ${LIBGBASAVE}/src/streaming/nor_prepare.cpp
    ${LIBGBASAVE}/src/streaming/save_memory.cpp
    ${LIBGBASAVE}/src/streaming/save_plan.cpp
)

target_include_directories(gbasave_streaming SYSTEM PUBLIC ${LIBGBASAVE}/include)
target_include_directories(gbasave_streaming PRIVATE ${LIBGBASAVE}/generated)

# OpenFlash core

add_library(openflash_core STATIC
    openflash_esp32/src/multiboot.cpp
    openflash_esp32/src/protocol.cpp
    openflash_esp32/src/packet_stream_parser.cpp
    openflash_esp32/src/request_handler.cpp
    openflash_esp32/src/save_patcher.cpp
    openflash_esp32/src/utilities.cpp
    openflash_esp32/src/cart_backup.cpp
    openflash_esp32/src/cart_list.cpp
    openflash_esp32/src/cart_manager.cpp
    openflash_esp32/src/game_fixes.cpp
    openflash_esp32/src/terminal.cpp
    openflash_esp32/src/config/config.cpp
    openflash_esp32/../../protocol/cart_layout.cpp
    openflash_esp32/../../protocol/crc16.cpp
    openflash_esp32/../../protocol/packet_encoder.cpp
)

target_include_directories(openflash_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/openflash_esp32/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../protocol
)

target_include_directories(openflash_core PRIVATE tests/host)
target_link_libraries(openflash_core PUBLIC gbasave_streaming)

# Request sender

add_library(openflash_sender STATIC
    sender/src/request_sender.cpp
    sender/src/mock_filesystem.cpp
)

target_include_directories(openflash_sender PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/sender/include
)

target_link_libraries(openflash_sender PUBLIC
    openflash_core
)

# Native tests

add_executable(test_openflash_protocol
    tests/test_protocol.cpp
)

target_link_libraries(test_openflash_protocol PRIVATE
    openflash_core
    openflash_sender
)

if(MSVC)
    target_compile_options(openflash_core PRIVATE
        /W4
        /permissive-
    )

    target_compile_options(openflash_sender PRIVATE
        /W4
        /permissive-
    )

    target_compile_options(test_openflash_protocol PRIVATE
        /W4
        /permissive-
    )
else()
    target_compile_options(openflash_core PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )

    target_compile_options(openflash_sender PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )

    target_compile_options(test_openflash_protocol PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
endif()

# CTest

enable_testing()

add_test(
    NAME openflash_protocol
    COMMAND test_openflash_protocol
)

add_executable(test_multiboot tests/test_multiboot.cpp)
target_link_libraries(test_multiboot PRIVATE openflash_core)
add_test(NAME multiboot COMMAND test_multiboot)

add_executable(test_cart tests/test_cart.cpp)
target_include_directories(test_cart PRIVATE ../protocol/tests tests/host)
target_link_libraries(test_cart PRIVATE openflash_core openflash_sender)
add_test(NAME cart COMMAND test_cart)

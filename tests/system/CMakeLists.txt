cmake_minimum_required(VERSION 3.20)
project(systemtesting LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED True)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -g")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -g")

# This test links the REAL microbus together with the field protocol
# (node + master + C daemon stand-in) to exercise the full stack in-process.
# Sources live in sibling component directories.
set(REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)

file(GLOB TEST_SOURCES
        "${REPO_ROOT}/protocol/fieldprotocol/src/*.cpp"
        "${REPO_ROOT}/protocol/fieldprotocol/test/*.cpp"
        "${REPO_ROOT}/protocol/microbus/src/*.cpp")

# Exclude the python ctypes boundary. (STM32 HAL bindings live in protocol/stm32/
# and are never globbed here, so they need no exclusion.)
list(FILTER TEST_SOURCES EXCLUDE REGEX "fieldprotocol/test/pythonApi.cpp")

add_executable(system_tests ${TEST_SOURCES})
target_include_directories(system_tests PRIVATE ${REPO_ROOT}/protocol)
# Real microbus (no USE_MOCK_MICROBUS); C daemon stand-in enabled.
target_compile_definitions(system_tests PRIVATE USE_FP_DAEMON)

# These host tests use assert even in optimised builds.
target_compile_options(system_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)

enable_testing()
add_test(NAME system_integration COMMAND system_tests)
add_test(NAME system_recovery COMMAND system_tests --recovery)
add_test(NAME system_outages COMMAND system_tests --outages)
set_tests_properties(system_integration system_recovery system_outages PROPERTIES TIMEOUT 240 LABELS "system")

target_sources(system_tests PRIVATE wireless.cpp)
target_sources(system_tests PRIVATE
    ${REPO_ROOT}/firmware/Libraries/wireless.cpp
    ${REPO_ROOT}/firmware/Libraries/battery.cpp)
target_compile_definitions(system_tests PRIVATE BATTERY_FIELDS_ONLY)
target_compile_definitions(system_tests PRIVATE TEST_WIRELESS)
add_test(NAME system_wireless COMMAND system_tests --wireless)
set_tests_properties(system_wireless PROPERTIES TIMEOUT 60 LABELS "system")
target_include_directories(system_tests PRIVATE
    ${REPO_ROOT}/firmware/Boards/Wireless/Core
    ${REPO_ROOT}/firmware/Boards/Wireless/Core/Inc)

# The Wi-Fi bridge instantiates different packet sizes and buffer pools.
# Keep these aliases out of the nRF24 test executable.
add_executable(wireless_esp_tests wirelessEsp.cpp
    ${REPO_ROOT}/firmware/Libraries/wireless.cpp
    ${REPO_ROOT}/protocol/microbus/src/microbus.cpp)
target_compile_definitions(wireless_esp_tests PRIVATE TEST_WIRELESS)
target_include_directories(wireless_esp_tests PRIVATE
    ${REPO_ROOT}/protocol ${REPO_ROOT}/firmware
    ${REPO_ROOT}/firmware/Boards/wireless-esp/include)
target_compile_options(wireless_esp_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
add_test(NAME system_wireless_esp COMMAND wireless_esp_tests)
set_tests_properties(system_wireless_esp PROPERTIES TIMEOUT 30 LABELS "system")

add_executable(wireless_esp_fast_tests wirelessEspFast.cpp
    ${REPO_ROOT}/firmware/Libraries/wireless.cpp
    ${REPO_ROOT}/protocol/microbus/src/microbus.cpp)
target_compile_definitions(wireless_esp_fast_tests PRIVATE TEST_WIRELESS)
target_include_directories(wireless_esp_fast_tests PRIVATE
    ${REPO_ROOT}/protocol ${REPO_ROOT}/firmware
    ${REPO_ROOT}/firmware/Boards/wireless-esp-fast/include)
target_compile_options(wireless_esp_fast_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
add_test(NAME system_wireless_esp_fast COMMAND wireless_esp_fast_tests)
set_tests_properties(system_wireless_esp_fast PROPERTIES TIMEOUT 30 LABELS "system")

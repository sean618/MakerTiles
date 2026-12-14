cmake_minimum_required(VERSION 3.28.3)
project(microbus)

# Specify the C++ standard
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

# set(EXECUTABLE_OUTPUT_PATH bin)

# Grab all source and test files - a bit messy but as this is a small project let's just keep it simple for now
FILE(GLOB TEST_SOURCES
        "src/*.cpp"
        "src/*.hpp"
        "test/*.cpp"
        "test/*.hpp")

list(FILTER TEST_SOURCES EXCLUDE REGEX "src/stm32F1SpiMaster.cpp")
list(FILTER TEST_SOURCES EXCLUDE REGEX "src/stm32G0SpiNode.cpp")

enable_testing()
add_executable(microbus_tests ${TEST_SOURCES})
# Keep assertions enabled in optimised test builds.
target_compile_options(microbus_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)

# Internal includes are protocol-relative ("microbus/src/...", "microbus/test/...").
# The parent of this dir (protocol/) is that root, whether microbus is built
# standalone or as a subdirectory of the top-level project.
target_include_directories(microbus_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)

# Add tests
add_test(NAME microbus_unit COMMAND microbus_tests)

# Exercise the Cortex-M guard with a simulated interrupt controller. Keep
# both the architecture selection and CMSIS stub private to this executable.
add_executable(microbus_interrupt_tests test/interrupts/main.cpp src/microbus.cpp)
target_include_directories(microbus_interrupt_tests PRIVATE test/interrupts ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(microbus_interrupt_tests PRIVATE MICROBUS_LOGGING=0)
target_compile_options(microbus_interrupt_tests PRIVATE
    "$<IF:$<CXX_COMPILER_ID:MSVC>,/U,-U>__ARM_ARCH_PROFILE"
    "$<IF:$<CXX_COMPILER_ID:MSVC>,/D,-D>__ARM_ARCH_PROFILE='M'")
target_compile_options(microbus_interrupt_tests PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
add_test(NAME microbus_interrupts COMMAND microbus_interrupt_tests)
set_tests_properties(microbus_interrupts PROPERTIES TIMEOUT 10)

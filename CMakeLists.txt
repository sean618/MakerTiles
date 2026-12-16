cmake_minimum_required(VERSION 3.20)
project(makertiles_system LANGUAGES C)

# One build tree, one test runner for the whole stack:
#   microbus            -> microbus_unit          (unit tests, host)
#   FieldProtocol       -> fieldprotocol_unit      (unit tests, mock microbus)
#                          + masterNodeSystem.so   (loaded by the Python daemon)
#   tests/firmware      -> production board modules with host peripherals
#   tests/system        -> system_integration      (full C stack, real microbus)
#   daemon              -> python_unit             (protocol encode/decode)
#                          python_integration       (daemon driving the C lib)
enable_testing()

# Internal includes are written relative to the protocol/ dir, e.g.
# "microbus/src/config.hpp", so protocol/ is the include search root for every
# subproject below (the repo root is also added for any root-relative paths).
include_directories(${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/protocol)

add_subdirectory(protocol/microbus)
add_subdirectory(protocol/fieldprotocol)
add_subdirectory(tests/firmware)
add_subdirectory(tests/system)

# ---------------------------------------------------------------------------
# Python daemon tests
# ---------------------------------------------------------------------------
# Use the same interpreter that build_and_test.sh checks for dependencies.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import pytest"
                    RESULT_VARIABLE PYTEST_STATUS ERROR_QUIET)
endif()
set(DAEMON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/daemon)

if(Python3_Interpreter_FOUND AND PYTEST_STATUS EQUAL 0)
    # Python package and tools share the daemon pytest configuration.
    add_test(NAME python_unit
             COMMAND ${Python3_EXECUTABLE} -m pytest -q tests --ignore=tests/test_main.py
             WORKING_DIRECTORY ${DAEMON_DIR})

    # Integration: the real Python daemon talks to the C field protocol through
    # the masterNodeSystem shared library (mock microbus transport). This is the
    # test that actually catches C<->Python wire-contract drift.
    add_test(NAME python_integration
             COMMAND ${Python3_EXECUTABLE} -m pytest -q tests/test_main.py
             WORKING_DIRECTORY ${DAEMON_DIR})
    # Hand the test the exact path of the lib we just built, wherever it landed.
    set_tests_properties(python_integration PROPERTIES
        ENVIRONMENT "MASTER_NODE_SYSTEM_LIB=$<TARGET_FILE:masterNodeSystem>")
else()
    message(WARNING "pytest not found - Python tests will be skipped. Install with: pip install pytest")
endif()

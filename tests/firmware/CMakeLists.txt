project(firmware_tests LANGUAGES CXX)

# Compile the real board wiring, project.h and device libraries. Only the
# MCU headers and node transport are replaced for the host.
function(add_board_test board)
    string(TOLOWER "${board}" name)
    set(target firmware_${name})
    set(core "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/Boards/${board}/Core")
    add_executable(${target} ${name}.cpp support/board.cpp
        ${core}/Src/board.cpp ${core}/Libraries/myAssert.cpp)
    foreach(module IN LISTS ARGN)
        target_sources(${target} PRIVATE ${core}/Libraries/${module}.cpp)
    endforeach()
    target_include_directories(${target} PRIVATE support ${core}/Inc ${core})
    target_compile_features(${target} PRIVATE cxx_std_20)
    string(TOUPPER "${board}" module)
    target_compile_definitions(${target} PRIVATE FP_OWNED_STRINGS=0 TEST_${module})
    target_compile_options(${target} PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/UNDEBUG,-UNDEBUG>)
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES LABELS firmware TIMEOUT 10)
endfunction()

add_board_test(Battery battery batteryPower)
add_board_test(Temperature temperatureSensor hdc1080)

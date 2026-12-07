cmake_minimum_required(VERSION 3.31)
project(qvn_tsduck_probe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(TSDuck 3.45 REQUIRED)

add_executable(tsprobe src/main.cpp src/signalled_table.cpp src/table_probe.cpp)
add_executable(toolchain_check tests/toolchain_check.cpp)
foreach(target tsprobe toolchain_check)
    target_link_libraries(${target} PRIVATE TSDuck::tsduck)
    target_compile_options(${target} PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic -Werror>)
endforeach()

include(CTest)
if(BUILD_TESTING)
    find_program(TSP_EXECUTABLE tsp REQUIRED)
    set(streams "${CMAKE_CURRENT_BINARY_DIR}/streams")

    add_test(NAME streams COMMAND ${CMAKE_COMMAND} -DTSP=${TSP_EXECUTABLE} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/tests/tables
        -DOUTPUT=${streams} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/streams.cmake)
    set_tests_properties(streams PROPERTIES FIXTURES_SETUP streams)

    add_test(NAME toolchain COMMAND toolchain_check)

    # The emulator replays its file for ever, so the run is bounded and writes nothing.
    add_test(NAME tuner_emulator COMMAND ${TSP_EXECUTABLE} -I dvb --device-name ${streams}/emulator.xml --frequency 490000000
        -P until --packets 40000 -P count --total -O drop)
    set_tests_properties(tuner_emulator PROPERTIES FIXTURES_REQUIRED streams TIMEOUT 30
        PASS_REGULAR_EXPRESSION "counted 40,000 packets")

    # Registers one tsprobe run; options and expected texts are separated by '|'.
    function(probe_case name status options input expected)
        add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:tsprobe> -DSTATUS=${status} "-DOPTIONS=${options}"
            "-DINPUT=${input}" "-DEXPECTED=${expected}" -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/expect.cmake)
        set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED streams TIMEOUT 30)
    endfunction()

    probe_case(all_four 0 "" "${streams}/complete.ts"
        "PAT: transport stream 1|NIT: network 12288|service 101 'Probe One' by 'Quven'|EIT: table 0x4E|'Present show'|'Following show'")
    probe_case(sparse_schedule 0 "" "${streams}/complete.ts" "EIT: table 0x50|'Evening show'")
    probe_case(trace_log 0 "--log|trace" "${streams}/complete.ts" "section 0x")
    probe_case(only_pat 1 "" "${streams}/pat_only.ts" "PAT: |missing: NIT|missing: SDT|missing: EIT")
    probe_case(corrupt_crc 1 "" "${streams}/corrupt_sdt.ts" "missing: SDT|with a wrong CRC were dropped")
    probe_case(truncated_tail 0 "" "${streams}/truncated.ts" "100 byte(s) after the last whole packet")
    probe_case(lost_sync 0 "" "${streams}/desynchronised.ts" "1 packet(s) without a sync byte")
    probe_case(empty_file 2 "" "${streams}/empty.ts" "no transport packet")
    probe_case(not_a_stream 2 "" "${streams}/text.ts" "cannot detect TS file format")
    probe_case(absent_file 2 "" "${streams}/absent.ts" "cannot read")
    probe_case(directory_input 2 "" "${streams}" "cannot read")
    probe_case(unknown_log_level 2 "--log|loud" "${streams}/complete.ts" "usage: tsprobe")
endif()

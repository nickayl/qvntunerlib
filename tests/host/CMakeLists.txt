qvn_add_tests(qvn_host_tests
    SOURCES backend_catalogue_tests.cpp host_options_tests.cpp host_lifecycle_tests.cpp service_management_tests.cpp file_lineup_persistence_tests.cpp repeat_log_sink_tests.cpp
    LIBS qvn::host_options qvn::host_backends qvn::host_lifecycle qvn::host_persistence qvn::host_logging)
qvn_stage_satip_runtime(qvn_host_tests)
if(QVN_SENTRY)
    target_sources(qvn_host_tests PRIVATE sentry_telemetry_tests.cpp)
    target_link_libraries(qvn_host_tests PRIVATE qvn::host_sentry)
    qvn_stage_sentry_runtime(qvn_host_tests)
endif()
find_program(QVN_HOST_POWERSHELL NAMES pwsh)
if(QVN_HOST_POWERSHELL)
    add_test(NAME qvn_package_contract COMMAND ${QVN_HOST_POWERSHELL} -NoProfile -File
        ${PROJECT_SOURCE_DIR}/tests/packaging/native_package_contract_tests.ps1
        -Module ${PROJECT_SOURCE_DIR}/cmake/NativePackageContracts.psm1 -Work ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(qvn_package_contract PROPERTIES TIMEOUT 90)
endif()
find_program(QVN_HOST_TSP NAMES tsp HINTS "$ENV{ProgramFiles}/TSDuck/bin")
if(WIN32 AND QVN_HOST_POWERSHELL AND QVN_HOST_TSP AND TARGET qvn::tsduck)
    add_executable(qvn_host_break_probe console_break_probe.cpp)
    qvn_target_warnings(qvn_host_break_probe)
    qvn_stage_windows_runtime(qvn_host_break_probe)
    add_library(qvn_host_wrong_bridge SHARED wrong_bridge.cpp)
    qvn_target_warnings(qvn_host_wrong_bridge)
    add_test(NAME qvn_host_child_process
        COMMAND ${QVN_HOST_POWERSHELL} -NoProfile -File ${CMAKE_CURRENT_SOURCE_DIR}/child-process.ps1
            -Executable $<TARGET_FILE:qvntuner> -Tsp ${QVN_HOST_TSP}
            -Table ${PROJECT_SOURCE_DIR}/proofs/macos-tsduck/tests/tables/sdt.xml -Work ${CMAKE_CURRENT_BINARY_DIR}
            -ConsoleBreakProbe $<TARGET_FILE:qvn_host_break_probe> -WrongBridge $<TARGET_FILE:qvn_host_wrong_bridge>)
    set_tests_properties(qvn_host_child_process PROPERTIES TIMEOUT 90)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND QVN_HOST_POWERSHELL AND QVN_HOST_TSP AND TARGET qvn::tsduck)
    add_test(NAME qvn_host_systemd_process
        COMMAND ${QVN_HOST_POWERSHELL} -NoProfile -File ${CMAKE_CURRENT_SOURCE_DIR}/systemd-process.ps1
            -Executable $<TARGET_FILE:qvntuner> -Tsp ${QVN_HOST_TSP}
            -Table ${PROJECT_SOURCE_DIR}/proofs/macos-tsduck/tests/tables/sdt.xml -Work ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(qvn_host_systemd_process PROPERTIES TIMEOUT 90)
endif()
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT TEST qvntuner_runtime_closure)
    get_filename_component(compiler_bin "${CMAKE_OBJDUMP}" DIRECTORY)
    add_test(NAME qvntuner_runtime_closure COMMAND ${CMAKE_COMMAND}
        "-DEXECUTABLE=$<TARGET_FILE:qvntuner>" "-DOBJDUMP=${CMAKE_OBJDUMP}"
        "-DSEARCH_DIRS=${compiler_bin}" -DVERIFY_ONLY=ON -P "${PROJECT_SOURCE_DIR}/cmake/StageWindowsRuntime.cmake")
    set_tests_properties(qvntuner_runtime_closure PROPERTIES TIMEOUT 90)
endif()

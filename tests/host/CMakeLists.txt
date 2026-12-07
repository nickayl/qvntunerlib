qvn_add_tests(qvn_host_tests
    SOURCES backend_catalogue_tests.cpp host_options_tests.cpp host_lifecycle_tests.cpp
    LIBS qvn::host_options qvn::host_backends qvn::host_lifecycle)
find_program(QVN_HOST_POWERSHELL NAMES pwsh)
find_program(QVN_HOST_TSP NAMES tsp HINTS "$ENV{ProgramFiles}/TSDuck/bin")
if(WIN32 AND QVN_HOST_POWERSHELL AND QVN_HOST_TSP AND TARGET qvn::tsduck)
    add_test(NAME qvn_host_child_process
        COMMAND ${QVN_HOST_POWERSHELL} -NoProfile -File ${CMAKE_CURRENT_SOURCE_DIR}/child-process.ps1
            -Executable $<TARGET_FILE:qvntuner> -Tsp ${QVN_HOST_TSP}
            -Table ${PROJECT_SOURCE_DIR}/proofs/macos-tsduck/tests/tables/sdt.xml -Work ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(qvn_host_child_process PROPERTIES TIMEOUT 90)
    if(TARGET qvn_libhdhomerun)
        set_tests_properties(qvn_host_child_process PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:qvn_libhdhomerun>")
    endif()
endif()

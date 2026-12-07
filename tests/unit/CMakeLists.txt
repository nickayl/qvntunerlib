find_package(Catch2 3.16 CONFIG REQUIRED)

add_executable(qvn_unit_tests
    channel_numbering_tests.cpp
    frequency_tests.cpp
    guide_assembler_tests.cpp
    hdhomerun_discovery_tests.cpp
    hdhomerun_documents_tests.cpp
    hdhomerun_frontend_tests.cpp
    lcn_tests.cpp
    multiplex_sharing_tests.cpp
    no_dialogs.cpp
    packet_fan_out_tests.cpp
    multiplex_tests.cpp
    plp_tests.cpp
    scan_use_case_tests.cpp)
target_link_libraries(qvn_unit_tests PRIVATE qvn::delivery qvn::application qvn::domain Catch2::Catch2WithMain)
qvn_target_warnings(qvn_unit_tests)

include(Catch)
catch_discover_tests(qvn_unit_tests PROPERTIES TIMEOUT 90)
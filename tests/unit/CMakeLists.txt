find_package(Catch2 3.16 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_executable(qvn_unit_tests
    channel_numbering_tests.cpp
    frequency_tests.cpp
    guide_assembler_tests.cpp
    guide_store_tests.cpp
    hdhomerun_discovery_cases_tests.cpp
    hdhomerun_discovery_responder_tests.cpp
    hdhomerun_discovery_tests.cpp
    hdhomerun_documents_tests.cpp
    hdhomerun_frontend_tests.cpp
    host_options_tests.cpp
    lcn_tests.cpp
    lineup_assembler_tests.cpp
    multiplex_sharing_tests.cpp
    native_api_frontend_tests.cpp
    no_dialogs.cpp
    packet_fan_out_tests.cpp
    multiplex_tests.cpp
    plp_tests.cpp
    scan_job_tests.cpp
    scan_use_case_tests.cpp
    tuned_channel_streams_tests.cpp)
target_link_libraries(qvn_unit_tests PRIVATE qvn::host_options qvn::delivery qvn::application qvn::domain Catch2::Catch2WithMain)
target_link_libraries(qvn_unit_tests PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(qvn_unit_tests PRIVATE QVN_CONTRACT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../contract")
qvn_target_warnings(qvn_unit_tests)

include(Catch)
catch_discover_tests(qvn_unit_tests PROPERTIES TIMEOUT 90)
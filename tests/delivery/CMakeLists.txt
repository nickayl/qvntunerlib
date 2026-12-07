find_package(nlohmann_json CONFIG REQUIRED)

qvn_add_tests(qvn_delivery_tests
    SOURCES
        hdhomerun_discovery_cases_tests.cpp
        hdhomerun_discovery_responder_tests.cpp
        hdhomerun_discovery_tests.cpp
        hdhomerun_documents_tests.cpp
        hdhomerun_frontend_tests.cpp
        native_api_cases_tests.cpp
        native_api_frontend_tests.cpp
        recording_lease_frontend_tests.cpp
    LIBS qvn::delivery nlohmann_json::nlohmann_json)
target_compile_definitions(qvn_delivery_tests PRIVATE QVN_CONTRACT_DIR="${PROJECT_SOURCE_DIR}/tests/contract")

if(TARGET qvn::tsduck)
    target_sources(qvn_delivery_tests PRIVATE auto_stream_table_change_tests.cpp)
    target_link_libraries(qvn_delivery_tests PRIVATE qvn::tsduck)
    qvn_stage_tsduck_runtime(qvn_delivery_tests)
endif()

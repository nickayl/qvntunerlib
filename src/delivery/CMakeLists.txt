include(FetchContent)
# The registry trails the publisher, so the release is taken by its tag.
FetchContent_Declare(httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib
    GIT_TAG v0.70.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(httplib)
find_package(spdlog CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(qvn_delivery STATIC
    delivery_frontend.cpp
    hdhomerun_discovery.cpp
    hdhomerun_discovery_responder.cpp
    hdhomerun_documents.cpp
    hdhomerun_frontend.cpp
    json_text.cpp
    native_api_frontend.cpp
    system_recording_lease_ids.cpp
    recording_lease_documents.cpp
    udp_socket.cpp)
if(WIN32)
    target_link_libraries(qvn_delivery PUBLIC ws2_32 PRIVATE bcrypt)
endif()
add_library(qvn::delivery ALIAS qvn_delivery)
target_include_directories(qvn_delivery PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_delivery PUBLIC qvn::application httplib::httplib spdlog::spdlog PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(qvn_delivery PUBLIC QVN_VERSION="${PROJECT_VERSION}" PRIVATE SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE)
if(MSVC)
    target_compile_options(qvn_delivery PRIVATE /we4062)
endif()
qvn_target_warnings(qvn_delivery)
if(TARGET qvn::satip)
    target_sources(qvn_delivery PRIVATE satip_tuning.cpp satip_transport.cpp satip_reception_report.cpp satip_announcement.cpp satip_description_frontend.cpp)
    if(WIN32 AND NOT MSVC)
        target_sources(qvn_delivery PRIVATE satip_frontend_proxy.cpp)
    else()
        find_package(unofficial-live555 CONFIG REQUIRED)
        target_sources(qvn_delivery PRIVATE satip_frontend.cpp)
        target_link_libraries(qvn_delivery PRIVATE unofficial::liveMedia unofficial::BasicUsageEnvironment)
    endif()
    target_compile_definitions(qvn_delivery PUBLIC QVN_HAS_SATIP_FRONTEND=1)
    if(WIN32 AND MSVC)
        add_library(qvn_satip_bridge SHARED ../adapters/satip/satip_c.cpp)
        target_compile_definitions(qvn_satip_bridge PRIVATE QVN_SI_EXPORT)
        target_link_libraries(qvn_satip_bridge PRIVATE qvn::delivery qvn::satip)
        qvn_target_warnings(qvn_satip_bridge)
    endif()
endif()

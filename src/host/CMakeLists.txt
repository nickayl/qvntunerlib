add_library(qvn_host_options STATIC host_options.cpp)
add_library(qvn::host_options ALIAS qvn_host_options)
target_include_directories(qvn_host_options PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_options PUBLIC qvn::application)
qvn_target_warnings(qvn_host_options)

# The catalogue links whichever adapters this build holds and names each by a definition.
add_library(qvn_host_backends STATIC backend_catalogue.cpp built_in_backends.cpp)
add_library(qvn::host_backends ALIAS qvn_host_backends)
target_include_directories(qvn_host_backends PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_backends PUBLIC qvn::application)
foreach(_adapter IN ITEMS tsduck hdhomerun satip usbhost)
    if(TARGET qvn::${_adapter})
        string(TOUPPER ${_adapter} _name)
        target_link_libraries(qvn_host_backends PRIVATE qvn::${_adapter})
        target_compile_definitions(qvn_host_backends PRIVATE QVN_HAS_${_name})
    endif()
endforeach()
qvn_target_warnings(qvn_host_backends)

add_library(qvn_host_lifecycle STATIC host_lifecycles.cpp service_management.cpp stop_deadline.cpp)
if(WIN32)
    target_sources(qvn_host_lifecycle PRIVATE host_lifecycles_windows.cpp service_management_windows.cpp)
    target_link_libraries(qvn_host_lifecycle PRIVATE advapi32)
else()
    target_sources(qvn_host_lifecycle PRIVATE host_lifecycles_posix.cpp service_management_posix.cpp)
endif()
add_library(qvn::host_lifecycle ALIAS qvn_host_lifecycle)
target_include_directories(qvn_host_lifecycle PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_lifecycle PUBLIC qvn::application)
qvn_target_warnings(qvn_host_lifecycle)

add_library(qvn_host_persistence STATIC file_lineup_persistence.cpp logger_telemetry.cpp)
if(WIN32)
    target_sources(qvn_host_persistence PRIVATE atomic_snapshot_file_windows.cpp)
else()
    target_sources(qvn_host_persistence PRIVATE atomic_snapshot_file_posix.cpp)
endif()
find_package(nlohmann_json CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
add_library(qvn::host_persistence ALIAS qvn_host_persistence)
target_include_directories(qvn_host_persistence PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_persistence PUBLIC qvn::application spdlog::spdlog PRIVATE nlohmann_json::nlohmann_json)
qvn_target_warnings(qvn_host_persistence)

add_library(qvn_host_logging STATIC repeat_log_sink.cpp)
add_library(qvn::host_logging ALIAS qvn_host_logging)
target_include_directories(qvn_host_logging PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_logging PUBLIC spdlog::spdlog)
qvn_target_warnings(qvn_host_logging)

add_executable(qvntuner main.cpp)
target_link_libraries(qvntuner PRIVATE qvn::host_options qvn::host_backends qvn::host_lifecycle qvn::host_persistence qvn::host_logging qvn::delivery)
if(MSVC)
    # getenv is only read before any thread is started.
    target_compile_definitions(qvntuner PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
qvn_target_warnings(qvntuner)
if(WIN32 AND TARGET qvn_tsduck_bridge AND TSDuck_RUNTIME_DIR)
    add_custom_target(qvn_host_bridge_runtime
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:qvntuner>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_tsduck_bridge>
            "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll" ${QVN_TSDUCK_CONFIGURATION}
            $<TARGET_FILE_DIR:qvntuner>
        DEPENDS qvn_tsduck_bridge)
    add_dependencies(qvntuner qvn_host_bridge_runtime)
elseif(WIN32 AND QVN_TSDUCK_BRIDGE_DIR)
    file(GLOB _bridge_configuration "${QVN_TSDUCK_BRIDGE_DIR}/tscore.*.names" "${QVN_TSDUCK_BRIDGE_DIR}/tscore.*.xml"
        "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.*.names" "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.*.xml")
    add_custom_target(qvn_host_bridge_runtime
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:qvntuner>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QVN_TSDUCK_BRIDGE_DIR}/qvn_tsduck_bridge.dll"
            "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.dll" "${QVN_TSDUCK_BRIDGE_DIR}/tscore.dll" ${_bridge_configuration}
            $<TARGET_FILE_DIR:qvntuner>)
    add_dependencies(qvntuner qvn_host_bridge_runtime)
endif()
if(WIN32 AND TARGET qvn_libhdhomerun)
    add_custom_command(TARGET qvntuner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_libhdhomerun> $<TARGET_FILE_DIR:qvntuner>)
endif()

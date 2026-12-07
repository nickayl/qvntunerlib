if(NOT TARGET qvn::tsduck)
    return()
endif()
if(NOT WIN32 OR TARGET qvn_tsduck_native)
    # An imported target is seen only from the folder that found it.
    find_package(TSDuck 3.45 REQUIRED)
    find_package(Catch2 3.16 CONFIG REQUIRED)

    add_executable(qvn_tsduck_tests
        ../../src/host/backend_catalogue.cpp
        ../support/no_dialogs.cpp
        event_reader_tests.cpp
        nit_carrier_tests.cpp
        platform_lifetime_tests.cpp
        service_filter_tests.cpp
        ts_file_tests.cpp)
    if(WIN32)
        set(_native qvn_tsduck_native)
    else()
        set(_native qvn::tsduck)
    endif()
    target_link_libraries(qvn_tsduck_tests PRIVATE ${_native} TSDuck::tsduck Catch2::Catch2WithMain)
    if(MSVC)
        # TSDuck's headers are not clean at /W4.
        target_compile_options(qvn_tsduck_tests PRIVATE /W3 /WX /permissive- /utf-8)
    else()
        qvn_target_warnings(qvn_tsduck_tests)
    endif()
    if(WIN32)
        add_custom_command(TARGET qvn_tsduck_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
                ${QVN_TSDUCK_CONFIGURATION} $<TARGET_FILE_DIR:qvn_tsduck_tests>)
    endif()

    include(Catch)
    catch_discover_tests(qvn_tsduck_tests PROPERTIES TIMEOUT 60 DISCOVERY_MODE PRE_TEST)
endif()

if(WIN32)
    find_package(spdlog CONFIG REQUIRED)
    add_executable(qvn_tsduck_proxy_tests proxy_tests.cpp ../support/no_dialogs.cpp)
    target_link_libraries(qvn_tsduck_proxy_tests PRIVATE qvn::tsduck Catch2::Catch2WithMain spdlog::spdlog)
    qvn_target_warnings(qvn_tsduck_proxy_tests)
    if(TARGET qvn_tsduck_bridge)
        set(_bridge_dir "$<TARGET_FILE_DIR:qvn_tsduck_bridge>")
        add_dependencies(qvn_tsduck_proxy_tests qvn_tsduck_bridge)
        set(_bridge_runtime "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll" ${QVN_TSDUCK_CONFIGURATION})
    elseif(QVN_TSDUCK_BRIDGE_DIR)
        set(_bridge_dir "${QVN_TSDUCK_BRIDGE_DIR}")
        file(GLOB _bridge_configuration "${_bridge_dir}/tscore.*.names" "${_bridge_dir}/tscore.*.xml"
            "${_bridge_dir}/tsduck.*.names" "${_bridge_dir}/tsduck.*.xml")
        set(_bridge_runtime "${_bridge_dir}/tsduck.dll" "${_bridge_dir}/tscore.dll" ${_bridge_configuration})
    endif()
    if(_bridge_dir)
        set_property(TARGET qvn_tsduck_proxy_tests APPEND PROPERTY LINK_DEPENDS "${_bridge_dir}/qvn_tsduck_bridge.dll")
        target_compile_definitions(qvn_tsduck_proxy_tests PRIVATE QVN_TSDUCK_BRIDGE_AVAILABLE)
        add_custom_command(TARGET qvn_tsduck_proxy_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_bridge_dir}/qvn_tsduck_bridge.dll"
                ${_bridge_runtime} $<TARGET_FILE_DIR:qvn_tsduck_proxy_tests>)
    endif()
    include(Catch)
    qvn_stage_windows_runtime(qvn_tsduck_proxy_tests)
    catch_discover_tests(qvn_tsduck_proxy_tests PROPERTIES TIMEOUT 90 DISCOVERY_MODE PRE_TEST)

    foreach(_kind absent incompatible old_minor)
        set(_refusal qvn_tsduck_${_kind}_tests)
        add_executable(${_refusal} proxy_refusal_tests.cpp ../support/no_dialogs.cpp)
        target_link_libraries(${_refusal} PRIVATE qvn::tsduck Catch2::Catch2WithMain)
        qvn_target_warnings(${_refusal})
        set_target_properties(${_refusal} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${_kind}")
        qvn_stage_windows_runtime(${_refusal})
        catch_discover_tests(${_refusal} TEST_PREFIX "${_kind}: " PROPERTIES TIMEOUT 90 DISCOVERY_MODE PRE_TEST)
    endforeach()
    add_library(qvn_tsduck_incompatible_bridge SHARED incompatible_bridge.cpp)
    target_include_directories(qvn_tsduck_incompatible_bridge PRIVATE ${PROJECT_SOURCE_DIR}/src)
    target_compile_definitions(qvn_tsduck_incompatible_bridge PRIVATE QVN_TD_EXPORT)
    set_target_properties(qvn_tsduck_incompatible_bridge PROPERTIES PREFIX "" OUTPUT_NAME qvn_tsduck_bridge
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incompatible")
    target_compile_definitions(qvn_tsduck_incompatible_tests PRIVATE QVN_TD_WRONG_VERSION)
    add_dependencies(qvn_tsduck_incompatible_tests qvn_tsduck_incompatible_bridge)

    add_library(qvn_tsduck_old_minor_bridge SHARED old_minor_bridge.cpp)
    target_include_directories(qvn_tsduck_old_minor_bridge PRIVATE ${PROJECT_SOURCE_DIR}/src)
    target_compile_definitions(qvn_tsduck_old_minor_bridge PRIVATE QVN_TD_EXPORT)
    set_target_properties(qvn_tsduck_old_minor_bridge PROPERTIES PREFIX "" OUTPUT_NAME qvn_tsduck_bridge
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/old_minor" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/old_minor")
    target_compile_definitions(qvn_tsduck_old_minor_tests PRIVATE QVN_TD_OLD_MINOR)
    add_dependencies(qvn_tsduck_old_minor_tests qvn_tsduck_old_minor_bridge)

    if(TARGET qvn_tsduck_bridge)
        add_executable(qvn_tsduck_abi_tests abi_tests.cpp ../support/no_dialogs.cpp)
        target_link_libraries(qvn_tsduck_abi_tests PRIVATE qvn_tsduck_bridge qvn::application Catch2::Catch2WithMain)
        qvn_target_warnings(qvn_tsduck_abi_tests)
        add_custom_command(TARGET qvn_tsduck_abi_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:qvn_tsduck_bridge>"
                ${_bridge_runtime} $<TARGET_FILE_DIR:qvn_tsduck_abi_tests>)
        catch_discover_tests(qvn_tsduck_abi_tests PROPERTIES TIMEOUT 90 DISCOVERY_MODE PRE_TEST)
    endif()
endif()

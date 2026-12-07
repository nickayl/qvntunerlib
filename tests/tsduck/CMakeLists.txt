if(NOT TARGET qvn::tsduck)
    return()
endif()
if(NOT WIN32 OR TARGET qvn_tsduck_native)
    # An imported target is seen only from the folder that found it.
    find_package(TSDuck 3.45 REQUIRED)
    find_package(Catch2 3.16 CONFIG REQUIRED)

    add_executable(qvn_tsduck_tests
        ../support/no_dialogs.cpp
        event_reader_tests.cpp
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
    add_executable(qvn_tsduck_proxy_tests proxy_tests.cpp ../support/no_dialogs.cpp)
    target_link_libraries(qvn_tsduck_proxy_tests PRIVATE qvn::tsduck Catch2::Catch2WithMain)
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
        target_compile_definitions(qvn_tsduck_proxy_tests PRIVATE QVN_TSDUCK_BRIDGE_AVAILABLE)
        add_custom_command(TARGET qvn_tsduck_proxy_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_bridge_dir}/qvn_tsduck_bridge.dll"
                ${_bridge_runtime} $<TARGET_FILE_DIR:qvn_tsduck_proxy_tests>)
    endif()
    include(Catch)
    catch_discover_tests(qvn_tsduck_proxy_tests PROPERTIES TIMEOUT 90 DISCOVERY_MODE PRE_TEST)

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

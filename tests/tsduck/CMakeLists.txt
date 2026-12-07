if(NOT TARGET qvn::tsduck)
    return()
endif()
# An imported target is seen only from the folder that found it.
find_package(TSDuck 3.45 REQUIRED)
find_package(Catch2 3.16 CONFIG REQUIRED)

add_executable(qvn_tsduck_tests
    ../support/no_dialogs.cpp
    event_reader_tests.cpp
    service_filter_tests.cpp
    ts_file_tests.cpp)
target_link_libraries(qvn_tsduck_tests PRIVATE qvn::tsduck TSDuck::tsduck Catch2::Catch2WithMain)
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
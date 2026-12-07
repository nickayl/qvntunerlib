add_library(qvn_host_options STATIC host_options.cpp)
add_library(qvn::host_options ALIAS qvn_host_options)
target_include_directories(qvn_host_options PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_options PUBLIC qvn::domain)
qvn_target_warnings(qvn_host_options)

if(NOT TARGET qvn::tsduck)
    message(STATUS "TSDuck not found: the qvntuner host is left out of this build.")
    return()
endif()

add_executable(qvntuner main.cpp)
target_link_libraries(qvntuner PRIVATE qvn::host_options qvn::tsduck qvn::delivery)
if(MSVC)
    # getenv is only read before any thread is started.
    target_compile_definitions(qvntuner PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
qvn_target_warnings(qvntuner)
if(WIN32)
    add_custom_command(TARGET qvntuner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
            ${QVN_TSDUCK_CONFIGURATION} $<TARGET_FILE_DIR:qvntuner>)
endif()
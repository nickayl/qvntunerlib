add_library(qvn_host_options STATIC host_options.cpp)
add_library(qvn::host_options ALIAS qvn_host_options)
target_include_directories(qvn_host_options PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_options PUBLIC qvn::domain)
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

add_library(qvn_host_lifecycle STATIC host_lifecycles.cpp)
add_library(qvn::host_lifecycle ALIAS qvn_host_lifecycle)
target_include_directories(qvn_host_lifecycle PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_host_lifecycle PUBLIC qvn::application)
qvn_target_warnings(qvn_host_lifecycle)

add_executable(qvntuner main.cpp)
target_link_libraries(qvntuner PRIVATE qvn::host_options qvn::host_backends qvn::host_lifecycle qvn::delivery)
if(MSVC)
    # getenv is only read before any thread is started.
    target_compile_definitions(qvntuner PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
qvn_target_warnings(qvntuner)
if(WIN32 AND TARGET qvn::tsduck)
    add_custom_command(TARGET qvntuner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
            ${QVN_TSDUCK_CONFIGURATION} $<TARGET_FILE_DIR:qvntuner>)
endif()
if(WIN32 AND TARGET qvn_tsduck_bridge)
    add_dependencies(qvntuner qvn_tsduck_bridge)
    add_custom_command(TARGET qvntuner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_tsduck_bridge> $<TARGET_FILE_DIR:qvntuner>)
endif()
if(WIN32 AND TARGET qvn_libhdhomerun)
    add_custom_command(TARGET qvntuner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_libhdhomerun> $<TARGET_FILE_DIR:qvntuner>)
endif()

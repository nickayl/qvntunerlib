# libFuzzer targets, built only where the compiler brings it: MSVC or Clang.
function(qvn_fuzz_target name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN})
    if(MSVC)
        target_compile_options(${name} PRIVATE /W3 /utf-8)
        target_link_options(${name} PRIVATE /INCREMENTAL:NO)
    else()
        target_link_options(${name} PRIVATE -fsanitize=fuzzer)
    endif()
endfunction()

qvn_fuzz_target(discovery_fuzz qvn::delivery)
qvn_fuzz_target(host_options_fuzz qvn::host_options)
if(TARGET qvn::tsduck)
    find_package(TSDuck 3.45 REQUIRED)
    qvn_fuzz_target(event_fuzz qvn::tsduck TSDuck::tsduck)
    if(WIN32)
        add_custom_command(TARGET event_fuzz POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
                ${QVN_TSDUCK_CONFIGURATION} $<TARGET_FILE_DIR:event_fuzz>)
    endif()
endif()
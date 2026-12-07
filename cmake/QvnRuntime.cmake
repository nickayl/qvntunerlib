# Stages the replaceable Windows decoder beside a host or a native interface test.
function(qvn_stage_tsduck_runtime target)
    if(NOT WIN32)
        return()
    endif()
    set(runtime_target "${target}_tsduck_runtime")
    if(TARGET qvn_tsduck_bridge AND TSDuck_RUNTIME_DIR)
        add_custom_target(${runtime_target}
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_tsduck_bridge>
                "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll" ${QVN_TSDUCK_CONFIGURATION}
                $<TARGET_FILE_DIR:${target}>
            DEPENDS qvn_tsduck_bridge VERBATIM)
        add_dependencies(${target} ${runtime_target})
    elseif(QVN_TSDUCK_BRIDGE_DIR)
        file(GLOB configuration "${QVN_TSDUCK_BRIDGE_DIR}/tscore.*.names" "${QVN_TSDUCK_BRIDGE_DIR}/tscore.*.xml"
            "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.*.names" "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.*.xml")
        add_custom_target(${runtime_target}
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QVN_TSDUCK_BRIDGE_DIR}/qvn_tsduck_bridge.dll"
                "${QVN_TSDUCK_BRIDGE_DIR}/tsduck.dll" "${QVN_TSDUCK_BRIDGE_DIR}/tscore.dll" ${configuration}
                $<TARGET_FILE_DIR:${target}> VERBATIM)
        add_dependencies(${target} ${runtime_target})
    endif()
endfunction()

# Stages and verifies all non-system imports of each MinGW executable.
function(qvn_stage_windows_runtime target)
    if(NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        return()
    endif()
    get_filename_component(compiler_bin "${CMAKE_OBJDUMP}" DIRECTORY)
    set(search_dirs "${compiler_bin}")
    if(TARGET qvn_libhdhomerun)
        list(APPEND search_dirs "$<TARGET_FILE_DIR:qvn_libhdhomerun>")
    endif()
    set(script "${PROJECT_SOURCE_DIR}/cmake/StageWindowsRuntime.cmake")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DEXECUTABLE=$<TARGET_FILE:${target}>" "-DOBJDUMP=${CMAKE_OBJDUMP}"
            "-DSEARCH_DIRS=${search_dirs}" -P "${script}" VERBATIM)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${script}")
    if(BUILD_TESTING AND NOT target STREQUAL "qvntuner")
        add_test(NAME ${target}_runtime_closure COMMAND ${CMAKE_COMMAND}
            "-DEXECUTABLE=$<TARGET_FILE:${target}>" "-DOBJDUMP=${CMAKE_OBJDUMP}"
            "-DSEARCH_DIRS=${search_dirs}" -DVERIFY_ONLY=ON -P "${script}")
        set_tests_properties(${target}_runtime_closure PROPERTIES TIMEOUT 90)
    endif()
endfunction()

# Stages the C API DLL before any executable or test discovery runs.
function(qvn_stage_sentry_runtime target)
    if(WIN32 AND QVN_SENTRY)
        set(runtime_target "${target}_sentry_runtime")
        add_custom_target(${runtime_target}
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:sentry::sentry> $<TARGET_FILE_DIR:${target}> VERBATIM)
        add_dependencies(${target} ${runtime_target})
    endif()
endfunction()

# Stages the MSVC SAT>IP producer and its exact colocated runtime for MinGW.
function(qvn_stage_satip_runtime target)
    if(NOT WIN32 OR MSVC OR NOT QVN_SATIP_BRIDGE_DIR)
        return()
    endif()
    file(GLOB runtime LIST_DIRECTORIES false "${QVN_SATIP_BRIDGE_DIR}/*.dll")
    set(runtime_target "${target}_satip_runtime")
    add_custom_target(${runtime_target}
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${runtime} $<TARGET_FILE_DIR:${target}> VERBATIM)
    add_dependencies(${target} ${runtime_target})
endfunction()

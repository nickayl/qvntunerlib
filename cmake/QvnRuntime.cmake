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

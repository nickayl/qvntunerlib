if(TARGET qvn_hdhomerun)
    set(CMAKE_CATCH_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
    qvn_add_tests(qvn_hdhomerun_tests SOURCES hdhomerun_channel_tests.cpp LIBS qvn::hdhomerun qvn::delivery)
    if(WIN32)
        add_custom_command(TARGET qvn_hdhomerun_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:qvn_libhdhomerun> $<TARGET_FILE_DIR:qvn_hdhomerun_tests>)
    endif()
endif()

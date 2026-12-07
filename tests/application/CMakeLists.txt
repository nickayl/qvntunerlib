qvn_add_tests(qvn_application_tests
    SOURCES
        carrier_grammar_tests.cpp
        channel_numbering_tests.cpp
        european_band_plan_tests.cpp
        guide_assembler_tests.cpp
        guide_store_tests.cpp
        lineup_assembler_tests.cpp
        lineup_origin_tests.cpp
        multiplex_identity_tests.cpp
        multiplex_sharing_tests.cpp
        native_status_map_tests.cpp
        packet_fan_out_tests.cpp
        scan_job_tests.cpp
        scan_use_case_tests.cpp
        slow_consumer_tests.cpp
        tuned_channel_streams_tests.cpp
    LIBS qvn::application)

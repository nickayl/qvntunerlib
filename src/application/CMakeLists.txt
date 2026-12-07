add_library(qvn_application STATIC
    carrier_grammar.cpp
    channel_numbering.cpp
    european_band_plan.cpp
    guide_assembler.cpp
    guide_store.cpp
    lineup.cpp
    lineup_assembler.cpp
    lineup_guide.cpp
    multiplex_sharing.cpp
    packet_fan_out.cpp
    scan_job.cpp
    scan_use_case.cpp
    tuned_channel_streams.cpp)
add_library(qvn::application ALIAS qvn_application)
target_include_directories(qvn_application PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_application PUBLIC qvn::domain)
qvn_target_warnings(qvn_application)

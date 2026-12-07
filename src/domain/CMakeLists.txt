add_library(qvn_domain STATIC
    frequency.cpp
    plp.cpp)
add_library(qvn::domain ALIAS qvn_domain)
target_include_directories(qvn_domain PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
qvn_target_warnings(qvn_domain)
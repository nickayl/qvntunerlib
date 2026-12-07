add_library(qvn_delivery STATIC
    hdhomerun_documents.cpp)
add_library(qvn::delivery ALIAS qvn_delivery)
target_include_directories(qvn_delivery PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(qvn_delivery PUBLIC qvn::application)
qvn_target_warnings(qvn_delivery)
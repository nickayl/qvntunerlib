# The adapter joins the build once its first source exists; its target is qvn::bda.
if(NOT WIN32 OR NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/bda_vendor_extensions.cpp)
    return()
endif()

file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(qvn_bda STATIC ${_sources})
add_library(qvn::bda ALIAS qvn_bda)
target_include_directories(qvn_bda PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(qvn_bda PUBLIC qvn::application)
qvn_target_warnings(qvn_bda)

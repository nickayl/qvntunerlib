# The adapter joins the build once its first source exists; its target is qvn::hdhomerun.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/hdhomerun_backend.cpp)
    return()
endif()

file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(qvn_hdhomerun STATIC ${_sources})
add_library(qvn::hdhomerun ALIAS qvn_hdhomerun)
target_include_directories(qvn_hdhomerun PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(qvn_hdhomerun PUBLIC qvn::application)
qvn_target_warnings(qvn_hdhomerun)
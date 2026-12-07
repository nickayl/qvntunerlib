# The adapter joins the build once its first source exists; its target is qvn::satip.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/satip_backend.cpp)
    return()
endif()

file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(qvn_satip STATIC ${_sources})
add_library(qvn::satip ALIAS qvn_satip)
target_include_directories(qvn_satip PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(qvn_satip PUBLIC qvn::application)
qvn_target_warnings(qvn_satip)
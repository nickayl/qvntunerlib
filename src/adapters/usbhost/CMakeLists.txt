# The adapter joins the build once its first source exists; its target is qvn::usbhost.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/usbhost_backend.cpp)
    return()
endif()

file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(qvn_usbhost STATIC ${_sources})
add_library(qvn::usbhost ALIAS qvn_usbhost)
target_include_directories(qvn_usbhost PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(qvn_usbhost PUBLIC qvn::application)
qvn_target_warnings(qvn_usbhost)
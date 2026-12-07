cmake_minimum_required(VERSION 3.31)
project(qvntuner VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(QvnWarnings)

add_subdirectory(src/domain)
add_subdirectory(src/application)
add_subdirectory(src/adapters/tsduck)
add_subdirectory(src/delivery)
add_subdirectory(src/host)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests/unit)
    add_subdirectory(tests/tsduck)
endif()
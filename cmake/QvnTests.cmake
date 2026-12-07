# Adds the test executable of one module: its cases, the shared support, and discovery by CTest.
function(qvn_add_tests name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBS")
    add_executable(${name} ${arg_SOURCES} ${PROJECT_SOURCE_DIR}/tests/support/no_dialogs.cpp)
    target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
    target_link_libraries(${name} PRIVATE ${arg_LIBS} Catch2::Catch2WithMain)
    qvn_target_warnings(${name})
    catch_discover_tests(${name} PROPERTIES TIMEOUT 90)
endfunction()
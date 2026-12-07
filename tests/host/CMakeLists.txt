qvn_add_tests(qvn_host_tests
    SOURCES backend_catalogue_tests.cpp host_options_tests.cpp
    LIBS qvn::host_options qvn::host_backends)
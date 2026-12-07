if(TARGET qvn::bda)
    qvn_add_tests(qvn_bda_tests SOURCES vendor_extensions_tests.cpp LIBS qvn::bda)
endif()

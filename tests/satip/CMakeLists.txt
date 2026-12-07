if(TARGET qvn::satip)
    qvn_add_tests(qvn_satip_tests SOURCES satip_tests.cpp satip_frontend_tests.cpp LIBS qvn::satip qvn::delivery)
endif()

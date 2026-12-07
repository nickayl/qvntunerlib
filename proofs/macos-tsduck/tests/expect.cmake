# Runs tsprobe once and fails unless its exit status and every expected text match.

string(REPLACE "|" ";" options "${OPTIONS}")
string(REPLACE "|" ";" expected "${EXPECTED}")
execute_process(COMMAND "${PROBE}" ${options} "${INPUT}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE log)

if(NOT status EQUAL STATUS)
    message(FATAL_ERROR "exit status ${status} instead of ${STATUS}\n${output}\n${log}")
endif()
foreach(text IN LISTS expected)
    string(FIND "${output}${log}" "${text}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "'${text}' is absent\n${output}\n${log}")
    endif()
endforeach()

# Writes the transport streams the cases read: -DTSP=<tsp> -DSOURCE=<tables> -DOUTPUT=<folder>.

function(tsp)
    execute_process(COMMAND "${TSP}" ${ARGN} RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "tsp ${ARGN} ended with ${status}")
    endif()
endfunction()

file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

tsp(--bitrate 1000000 -I null 20000
    -P inject "${SOURCE}/pat.xml" --pid 0x0000 --inter-packet 100
    -P inject "${SOURCE}/nit.xml" --pid 0x0010 --inter-packet 110
    -P inject "${SOURCE}/sdt.xml" --pid 0x0011 --inter-packet 120 --stuffing
    -P inject "${SOURCE}/eit.xml" --pid 0x0012 --inter-packet 30 --eit-normalization --eit-base-date 2026/12/07
    -O file "${OUTPUT}/complete.ts")

tsp(--bitrate 1000000 -I null 2000
    -P inject "${SOURCE}/pat.xml" --pid 0x0000 --inter-packet 100
    -O file "${OUTPUT}/pat_only.ts")

# One byte of every SDT section is overwritten, so its CRC no longer matches.
tsp(-I file "${OUTPUT}/complete.ts"
    -P filter --pid 0x0011 --set-label 1
    -P craft --only-label 1 --offset-pattern 12 --payload-pattern FF --no-repeat
    -O file "${OUTPUT}/corrupt_sdt.ts")

string(REPEAT "x" 100 tail)
file(COPY_FILE "${OUTPUT}/complete.ts" "${OUTPUT}/truncated.ts")
file(APPEND "${OUTPUT}/truncated.ts" "${tail}")

string(REPEAT "x" 188 packet)
file(COPY_FILE "${OUTPUT}/complete.ts" "${OUTPUT}/desynchronised.ts")
file(APPEND "${OUTPUT}/desynchronised.ts" "${packet}")

file(WRITE "${OUTPUT}/emulator.xml" [=[<?xml version="1.0" encoding="UTF-8"?>
<tsduck>
  <defaults delivery="DVB-T" bandwidth="8000000"/>
  <channel frequency="490000000" file="complete.ts"/>
</tsduck>
]=])

file(WRITE "${OUTPUT}/empty.ts" "")
string(REPEAT "not a transport stream " 20 text)
file(WRITE "${OUTPUT}/text.ts" "${text}")

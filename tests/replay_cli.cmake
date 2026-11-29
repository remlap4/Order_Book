# Exercise the actual executable and compare byte-for-byte with an independent
# fixture, including a repeated run and stdin. Keep temporary inputs in the build.
file(READ "${SOURCE_DIR}/data/replay.expected.txt" expected)
foreach(mode IN ITEMS file repeat stdin)
    if(mode STREQUAL "stdin")
        execute_process(COMMAND "${CLI}" - INPUT_FILE "${SOURCE_DIR}/data/replay.txt"
            RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
    else()
        execute_process(COMMAND "${CLI}" "${SOURCE_DIR}/data/replay.txt"
            RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
    endif()
    if(NOT status STREQUAL "0" OR NOT actual STREQUAL expected OR NOT error STREQUAL "")
        message(FATAL_ERROR "${mode}: status=${status}\nstderr=${error}\nstdout=${actual}")
    endif()
endforeach()

file(WRITE "${BINARY_DIR}/empty-replay.txt" "# empty book\n\n")
execute_process(COMMAND "${CLI}" "${BINARY_DIR}/empty-replay.txt"
    RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT actual STREQUAL "FINAL 0\nBID EMPTY\nASK EMPTY\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Empty replay failed: ${status}: ${actual} ${error}")
endif()

# A syntactically invalid cancel must neither execute nor allow later commands;
# prior events remain visible, but there must be no successful final snapshot.
file(WRITE "${BINARY_DIR}/bad-replay.txt"
    "# comment\nADD 1 BUY 99 2\nCANCEL 1 extra\nADD 2 SELL 99 2\n")
execute_process(COMMAND "${CLI}" "${BINARY_DIR}/bad-replay.txt"
    RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
if(NOT status STREQUAL "1" OR NOT actual STREQUAL "1 ACCEPTED ADD 1\n"
        OR NOT error STREQUAL "error: line 3: wrong field count\n")
    message(FATAL_ERROR "Malformed replay failed: ${status}: ${actual} ${error}")
endif()

execute_process(COMMAND "${CLI}" "${BINARY_DIR}/missing-replay-file/input"
    RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
if(NOT status STREQUAL "1" OR NOT actual STREQUAL "" OR NOT error STREQUAL "error: cannot open input file\n")
    message(FATAL_ERROR "Missing-file handling failed: ${status}: ${actual} ${error}")
endif()
foreach(args IN ITEMS none extra)
    if(args STREQUAL "none")
        execute_process(COMMAND "${CLI}" RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
    else()
        execute_process(COMMAND "${CLI}" - extra RESULT_VARIABLE status OUTPUT_VARIABLE actual ERROR_VARIABLE error)
    endif()
    if(NOT status STREQUAL "2" OR NOT actual STREQUAL "" OR NOT error STREQUAL "usage: order_book_replay_cli <file|->\n")
        message(FATAL_ERROR "Usage handling failed: ${status}: ${actual} ${error}")
    endif()
endforeach()

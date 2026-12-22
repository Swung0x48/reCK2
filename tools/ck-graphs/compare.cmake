# Runs PROGRAM on TABLE and compares what it prints with EXPECTED.
execute_process(COMMAND ${PROGRAM} ${TABLE} OUTPUT_FILE ${RESULT} COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol ${RESULT} ${EXPECTED} RESULT_VARIABLE differs)
if(differs)
    message(FATAL_ERROR "${RESULT} differs from ${EXPECTED}")
endif()

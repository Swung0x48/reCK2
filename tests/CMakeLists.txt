# Each test is a plain executable built from tests/<name>.cpp and run by CTest.
function(reck2_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE reck2 reck2_warnings)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

reck2_add_test(codec_test)
reck2_add_test(interp_test)
reck2_add_test(program_test)
reck2_add_test(state_test)
reck2_add_test(value_test)

# The oracle replay on the hand-written trace (tools/oracle-replay).
add_executable(oracle_replay_test oracle_replay_test.cpp)
target_link_libraries(oracle_replay_test PRIVATE reck2_oracle_replay reck2_warnings)
add_test(NAME oracle_replay_test COMMAND oracle_replay_test ${CMAKE_CURRENT_SOURCE_DIR}/data/toy.trace)

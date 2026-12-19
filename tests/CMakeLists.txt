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

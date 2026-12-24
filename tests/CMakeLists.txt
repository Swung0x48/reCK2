# Each test is a plain executable built from tests/<name>.cpp and run by CTest.
function(reck2_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE reck2 reck2_warnings)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

reck2_add_test(codec_test)
reck2_add_test(image_test)
reck2_add_test(interp_test)
reck2_add_test(lean_test)
target_link_libraries(lean_test PRIVATE reck2_reference)
target_compile_definitions(lean_test PRIVATE RECK2_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
reck2_add_test(program_test)
reck2_add_test(record_test)
reck2_add_test(sse_test)
reck2_add_test(state_test)
reck2_add_test(value_test)
reck2_add_test(vxmath_test)
reck2_add_test(x87_test)
# The transcendentals come from the shared library reck2_bochs_fpu; on Windows
# the test finds the DLL beside itself.
target_link_libraries(x87_test PRIVATE reck2_bochs_fpu)
if(WIN32)
    add_custom_command(TARGET x87_test POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:reck2_bochs_fpu> $<TARGET_FILE_DIR:x87_test>)
endif()

# The oracle replay on the hand-written trace (tools/oracle-replay).
add_executable(oracle_replay_test oracle_replay_test.cpp)
target_link_libraries(oracle_replay_test PRIVATE reck2_oracle_replay reck2_warnings)
add_test(NAME oracle_replay_test COMMAND oracle_replay_test ${CMAKE_CURRENT_SOURCE_DIR}/data/toy.trace
         ${CMAKE_CURRENT_SOURCE_DIR}/data/frames.trace ${CMAKE_CURRENT_SOURCE_DIR}/data/time_messages.trace)

# The handle layer (src/ck), only in a build with RECK2_CK. Its units include
# the Ballanced headers, so they take reck2_ck_warnings instead of
# reck2_warnings (no /Zc:__cplusplus, src/ck/CMakeLists.txt).
if(RECK2_CK)
    add_executable(ck_test ck_test.cpp)
    target_link_libraries(ck_test PRIVATE reck2_ck reck2_ck_warnings)
    add_test(NAME ck_test COMMAND ck_test)
    add_executable(world_test world_test.cpp)
    target_link_libraries(world_test PRIVATE reck2_ck reck2_ck_warnings reck2_tt_time_header)
    add_test(NAME world_test COMMAND world_test)
    add_test(NAME world_test_unknown COMMAND world_test unknown)
    set_tests_properties(world_test_unknown PROPERTIES PASS_REGULAR_EXPRESSION "has no world record")

    # Printed code with a site compiles: the text lean_test compares, over the block's own source.
    get_directory_property(reck2_blocks DIRECTORY ${PROJECT_SOURCE_DIR}/src/ck DEFINITION RECK2_BUILDINGBLOCKS_DIR)
    add_library(printed_site_check OBJECT printed_site.cpp)
    target_include_directories(printed_site_check PRIVATE ${PROJECT_SOURCE_DIR}/include ${reck2_blocks})
    target_link_libraries(printed_site_check PRIVATE reck2_ck_headers)

    # The blocks of this round use no inline member that writes or reads a
    # state bit of m_ObjectFlags (src/ck/inline_check.cmake).
    # Lists go in joined with "|", so that no step splits them.
    string(REPLACE ";" "|" reck2_lister "${RECK2_SYMBOL_LISTER}")
    add_test(NAME ck_inline_check COMMAND ${CMAKE_COMMAND} "-DLISTER=${reck2_lister}"
        "-DOBJECTS=$<JOIN:$<TARGET_OBJECTS:reck2_ck_inline_check>,|>"
        -P ${PROJECT_SOURCE_DIR}/src/ck/inline_check.cmake)
endif()

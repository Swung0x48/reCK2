# Each test is a plain executable built from tests/<name>.cpp and run by CTest.
function(reck2_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE reck2 reck2_warnings)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

reck2_add_test(codec_test)
reck2_add_test(image_test)
reck2_add_test(interp_test)

# The script lean_test prints, as a binary of its own, which it loads (lean/module.hpp).
add_executable(lean_test lean_test.cpp)
add_custom_command(OUTPUT printed_graph.cpp COMMAND lean_test print printed_graph.cpp DEPENDS lean_test)
add_library(printed_graph MODULE ${CMAKE_CURRENT_BINARY_DIR}/printed_graph.cpp)
target_include_directories(printed_graph PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME lean_test COMMAND lean_test $<TARGET_FILE:printed_graph>)
target_link_libraries(lean_test PRIVATE reck2 reck2_warnings reck2_reference)
target_compile_definitions(lean_test PRIVATE RECK2_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

reck2_add_test(nodes_test)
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

# The CK layer (src/ck), only in a build with RECK2_CK. Its units include
# the Ballanced headers, so they take reck2_ck_warnings instead of
# reck2_warnings (no /Zc:__cplusplus, src/ck/CMakeLists.txt).
if(RECK2_CK)
    add_executable(ck_test ck_test.cpp)
    target_link_libraries(ck_test PRIVATE reck2_ck reck2_ck_warnings)
    add_test(NAME ck_test COMMAND ck_test)
    add_executable(classes_test classes_test.cpp)
    target_link_libraries(classes_test PRIVATE reck2_ck reck2_ck_warnings)
    add_test(NAME classes_test COMMAND classes_test)
    add_executable(kernels_test kernels_test.cpp)
    target_link_libraries(kernels_test PRIVATE reck2_block_kernels reck2_ck reck2_ck_warnings)
    add_test(NAME kernels_test COMMAND kernels_test)
    add_executable(runner_test runner_test.cpp)
    target_link_libraries(runner_test PRIVATE reck2_block_kernels reck2_ck reck2_ck_warnings)
    add_test(NAME runner_test COMMAND runner_test)
    add_executable(snapshot_test snapshot_test.cpp)
    target_link_libraries(snapshot_test PRIVATE reck2_block_kernels reck2_ck reck2_ck_warnings)
    add_test(NAME snapshot_test COMMAND snapshot_test)
    add_executable(world_test world_test.cpp)
    target_link_libraries(world_test PRIVATE reck2_ck reck2_ck_warnings reck2_tt_time_header)
    add_test(NAME world_test COMMAND world_test)
    add_test(NAME world_test_unknown COMMAND world_test unknown)
    set_tests_properties(world_test_unknown PROPERTIES PASS_REGULAR_EXPRESSION "has no world record")

    # The script of site_test, made into a module as the tool does it with the kit of the engine at hand.
    add_executable(site_test site_test.cpp ${PROJECT_SOURCE_DIR}/tools/aot/make.cpp)
    find_package(Threads REQUIRED)
    target_link_libraries(site_test PRIVATE reck2_engine_table reck2_ck reck2_ck_warnings Threads::Threads)
    get_directory_property(reck2_kit DIRECTORY ${PROJECT_SOURCE_DIR}/src/ck DEFINITION RECK2_MODULE_KIT)
    target_compile_definitions(site_test PRIVATE RECK2_MODULE_KIT="${reck2_kit}/module_$<CONFIG>.rsp")
    # In the build and not in the test, because MSVC's compiler wants the environment a build has.
    set(site_modules ${CMAKE_CURRENT_BINARY_DIR}/site_modules)
    add_custom_command(OUTPUT ${site_modules}.made
        COMMAND site_test make ${site_modules} ${CMAKE_CXX_COMPILER}
        COMMAND ${CMAKE_COMMAND} -E touch ${site_modules}.made
        DEPENDS site_test ${reck2_kit}/module_$<CONFIG>.rsp VERBATIM)
    add_custom_target(site_modules ALL DEPENDS ${site_modules}.made)
    add_test(NAME site_test COMMAND site_test ${site_modules})
endif()

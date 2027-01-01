# Each test is a plain executable built from tests/<name>.cpp and run by CTest.
function(reck2_add_test name)
    add_executable(${name} ${name}.cpp ${ARGN})
    target_link_libraries(${name} PRIVATE reck2 reck2_warnings)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

reck2_add_test(codec_test)
reck2_add_test(interp_test)

# What engines keep for later runs is the host's.
reck2_add_test(kept_pack_test ${PROJECT_SOURCE_DIR}/hosts/own/kept_pack.cpp)

# With the script it prints, as that is expected to be. Printed code is compiled without warnings (reck2_module_kit).
# What puts scripts together from stencils belongs to an engine; without the blocks' sites it runs here too.
set(stencil_code ${PROJECT_SOURCE_DIR}/src/blocks)
reck2_add_test(lean_test data/printed_graph.cpp ${stencil_code}/stencil_code.cpp ${stencil_code}/stencil_set.cpp
    ${stencil_code}/code_memory.cpp ${stencil_code}/code_frames.cpp)
set_source_files_properties(data/printed_graph.cpp PROPERTIES COMPILE_OPTIONS $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
target_link_libraries(lean_test PRIVATE reck2_reference)
target_compile_definitions(lean_test PRIVATE RECK2_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
reck2_built_in_stencils(lean_test)
# These tests notice one hole of a stencil that is filled with the wrong number. Which ones they are asked about stands beside
# the table, since the numbers are the compiler's.
reck2_stencils_here(table)
set(holes)
if(table)
    cmake_path(REPLACE_EXTENSION table holes)
    if(EXISTS ${table})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${table})
        file(STRINGS ${table} holes REGEX "^[^#]")
    else()
        message(WARNING "No ${table}: nothing shows that a wrong number in this system's stencils would be noticed")
    endif()
endif()
foreach(hole IN LISTS holes)
    string(REPLACE " " ";" hole_of ${hole})
    string(REPLACE " " "_" hole ${hole})
    add_test(NAME lean_test_wrong_hole_${hole} COMMAND lean_test wrong-hole ${hole_of})
endforeach()

reck2_add_test(memory_test)
reck2_add_test(nodes_test)
reck2_add_test(program_test)
reck2_add_test(record_test)
reck2_add_test(sse_test)
reck2_add_test(state_test)
reck2_add_test(users_test)
reck2_add_test(value_test)
reck2_add_test(vxmath_test)
reck2_add_test(x87_test)

# The oracle replay on the hand-written trace (tools/oracle-replay).
add_executable(oracle_replay_test oracle_replay_test.cpp)
target_link_libraries(oracle_replay_test PRIVATE reck2_oracle_replay reck2_warnings)
add_test(NAME oracle_replay_test COMMAND oracle_replay_test ${CMAKE_CURRENT_SOURCE_DIR}/data/toy.trace
         ${CMAKE_CURRENT_SOURCE_DIR}/data/frames.trace ${CMAKE_CURRENT_SOURCE_DIR}/data/time_messages.trace)

# The CK layer (src/ck), only in a build with RECK2_CK. Its units include
# the Ballanced headers, so they take reck2_ck_warnings instead of
# reck2_warnings (no /Zc:__cplusplus, src/ck/CMakeLists.txt).
if(RECK2_CK)
    # Whether the blocks' sources of this pin keep an address of script state (tools/lent-addresses/check.py), and whether
    # that finds one that does.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        set(check ${PROJECT_SOURCE_DIR}/tools/lent-addresses/check.py)
        add_test(NAME reck2_lent_addresses COMMAND ${Python3_EXECUTABLE} ${check} ${RECK2_BUILDINGBLOCKS_DIR})
        add_test(NAME reck2_lent_addresses_finds COMMAND ${Python3_EXECUTABLE} ${check} ${CMAKE_CURRENT_SOURCE_DIR}/data/lent_addresses)
        set_property(TEST reck2_lent_addresses_finds PROPERTY WILL_FAIL ON)
    endif()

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

    # The script of site_test, made into a library as the tool does it with the kit of the engine at hand.
    add_executable(site_test site_test.cpp ${PROJECT_SOURCE_DIR}/tools/aot/make.cpp)
    find_package(Threads REQUIRED)
    include(${PROJECT_SOURCE_DIR}/sdk/allocator.cmake)
    target_link_libraries(site_test PRIVATE reck2_allocator reck2_engine_table reck2_block_kernels reck2_ck reck2_ck_warnings Threads::Threads)
    get_directory_property(reck2_kit DIRECTORY ${PROJECT_SOURCE_DIR}/src/ck DEFINITION RECK2_MODULE_KIT)
    target_compile_definitions(site_test PRIVATE RECK2_MODULE_KIT="${reck2_kit}/module_$<CONFIG>.rsp")
    # In the build and not in the test, because MSVC's compiler wants the environment a build has.
    set(site_library ${CMAKE_CURRENT_BINARY_DIR}/site_library)
    add_custom_command(OUTPUT ${site_library}.made
        COMMAND site_test make ${site_library} ${CMAKE_CXX_COMPILER}
        COMMAND ${CMAKE_COMMAND} -E touch ${site_library}.made
        DEPENDS site_test ${reck2_kit}/module_$<CONFIG>.rsp VERBATIM)
    add_custom_target(site_library ALL DEPENDS ${site_library}.made)
    add_test(NAME site_test COMMAND site_test ${site_library})

    # Whether a library and the program have one new and delete.
    add_library(program_new_library MODULE program_new_library.cpp)
    foreach(what IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS)
        set_property(TARGET program_new_library PROPERTY ${what} $<TARGET_PROPERTY:reck2_ck,INTERFACE_${what}>)
    endforeach()
    add_executable(program_new_test program_new_test.cpp)
    target_link_libraries(program_new_test PRIVATE reck2_engine_table reck2_block_kernels reck2_ck reck2_ck_warnings ${CMAKE_DL_LIBS})
    add_test(NAME program_new_test COMMAND program_new_test $<TARGET_FILE:program_new_library>)
endif()

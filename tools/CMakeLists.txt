# Command-line tools.

add_executable(reck2-dump reck2-dump/reck2-dump.cpp)
target_link_libraries(reck2-dump PRIVATE reck2 reck2_warnings)

# Smoke test: codec_test writes its example module to a file, reck2-dump reads
# it back.
set(reck2_example_file ${CMAKE_CURRENT_BINARY_DIR}/example.rck2)
add_test(NAME reck2_dump_write COMMAND codec_test ${reck2_example_file})
set_tests_properties(reck2_dump_write PROPERTIES FIXTURES_SETUP reck2_example)
add_test(NAME reck2_dump COMMAND reck2-dump ${reck2_example_file})
set_tests_properties(reck2_dump PROPERTIES FIXTURES_REQUIRED reck2_example
    PASS_REGULAR_EXPRESSION "graph \"Timer\".*hash [0-9a-f]+"
    FAIL_REGULAR_EXPRESSION "reck2-dump:")

# The oracle replay (docs/impl/n1-core.md S9). The replay itself is a small
# library so that tests/oracle_replay_test.cpp can drive it.
add_library(reck2_oracle_replay STATIC oracle-replay/replay.cpp)
target_include_directories(reck2_oracle_replay PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/oracle-replay)
target_link_libraries(reck2_oracle_replay PUBLIC reck2 PRIVATE reck2_warnings)

add_executable(reck2-oracle-replay oracle-replay/main.cpp)
target_link_libraries(reck2-oracle-replay PRIVATE reck2_oracle_replay reck2_warnings)

# The hand-written trace through the tool: three clean passes, or the refusal
# in a build whose sort is not the original one.
add_test(NAME reck2_oracle_replay COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/toy.trace)
if(RECK2_SORT STREQUAL "original")
    set_tests_properties(reck2_oracle_replay PROPERTIES PASS_REGULAR_EXPRESSION "RESULT: ZERO-DIFFERENCES")
else()
    set_tests_properties(reck2_oracle_replay PROPERTIES PASS_REGULAR_EXPRESSION "RESULT: REFUSED")
endif()

# Compiled building blocks against their instances in a trace (n1-handles.md
# H3), only in a build with RECK2_CK; in CTest on a hand-written trace.
if(RECK2_CK)
    add_executable(reck2-proto-check proto-check/main.cpp)
    target_link_libraries(reck2-proto-check PRIVATE reck2_ck reck2_ck_warnings)
    add_test(NAME reck2_proto_check
        COMMAND reck2-proto-check ${PROJECT_SOURCE_DIR}/tests/data/binary_switch.trace)
    set_tests_properties(reck2_proto_check PROPERTIES
        PASS_REGULAR_EXPRESSION "instance lines 1 .*RESULT: SAME")
endif()

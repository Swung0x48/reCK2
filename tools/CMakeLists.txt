# Command-line tools. oracle-replay is added in a later step.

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

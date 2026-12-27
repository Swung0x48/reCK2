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
# The lean code of the same module's root graphs (docs/spec/lean-code.md).
add_test(NAME reck2_dump_lean COMMAND reck2-dump --lean ${reck2_example_file})
set_tests_properties(reck2_dump_lean PROPERTIES FIXTURES_REQUIRED reck2_example
    PASS_REGULAR_EXPRESSION "code of %[0-9]+.*scan:.*callb b[0-9]+.*tail:.*ret"
    FAIL_REGULAR_EXPRESSION "reck2-dump:")

# The stencils' source, for tools/stencils/make.py, whose tables are committed: whether each was made of today's.
add_executable(reck2-stencils stencils/stencils.cpp)
target_link_libraries(reck2-stencils PRIVATE reck2 reck2_warnings)
set(reck2_stencils ${PROJECT_SOURCE_DIR}/src/blocks/stencils)
file(GLOB tables CONFIGURE_DEPENDS ${reck2_stencils}/*.inc)
foreach(table IN LISTS tables)
    cmake_path(GET table STEM system)
    set(sites ${reck2_stencils}/sites.txt)
    if(system MATCHES "-x86$")  # and the sites of blocks that keep a pointer in a parameter
        list(APPEND sites ${reck2_stencils}/sites-x86.txt)
    endif()
    add_test(NAME reck2_stencils_${system} COMMAND reck2-stencils ${sites} ${table})
endforeach()

# The trace line reader, shared by the replay and reck2-proto-check.
add_library(reck2_trace_lines STATIC oracle-replay/trace_lines.cpp)
target_include_directories(reck2_trace_lines PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/oracle-replay)
target_link_libraries(reck2_trace_lines PUBLIC reck2 PRIVATE reck2_warnings)

# The VM of a replay and the real kernels of this build (real_kernels.hpp): a
# build with the CK layer runs the RealBlocks rows' unchanged functions
# (docs/impl/n1-handles.md H4); without it there are none. Its CK unit takes
# reck2_ck_warnings, the replay's own units never include the CK headers.
if(RECK2_CK)
    add_library(reck2_real_kernels STATIC oracle-replay/real_kernels_ck.cpp)
    target_link_libraries(reck2_real_kernels PUBLIC reck2 PRIVATE reck2_block_kernels reck2_ck reck2_ck_warnings)
else()
    add_library(reck2_real_kernels STATIC oracle-replay/real_kernels_none.cpp)
    target_link_libraries(reck2_real_kernels PUBLIC reck2 PRIVATE reck2_warnings)
endif()

# The oracle replay (docs/impl/n1-core.md S9). The replay itself is a small
# library so that tests/oracle_replay_test.cpp can drive it.
add_library(reck2_oracle_replay STATIC
    oracle-replay/frames.cpp
    oracle-replay/real.cpp
    oracle-replay/replay.cpp
    oracle-replay/structure.cpp
    oracle-replay/times.cpp
)
target_include_directories(reck2_oracle_replay PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/oracle-replay)
target_link_libraries(reck2_oracle_replay PUBLIC reck2 reck2_trace_lines reck2_real_kernels
    PRIVATE reck2_reference reck2_warnings)

add_executable(reck2-oracle-replay oracle-replay/main.cpp)
target_link_libraries(reck2-oracle-replay PRIVATE reck2_oracle_replay reck2_warnings)

# The hand-written trace through the tool, as the product runs it: three clean
# passes, or the refusal in a build whose sort is not the original one. The
# check mode and the reference interpreter are oracle_replay_test's.
if(RECK2_SORT STREQUAL "original")
    set(reck2_expected
        "lean: graph Executes: [1-9][0-9]* on lean code .*, 0 in the reference interpreter.*RESULT: ZERO-DIFFERENCES")
else()
    set(reck2_expected "RESULT: REFUSED")
endif()
add_test(NAME reck2_oracle_replay COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/toy.trace)
set_tests_properties(reck2_oracle_replay PROPERTIES PASS_REGULAR_EXPRESSION "${reck2_expected}")

# The time table (n3-compile.md CB) of the same trace: its shape, not its
# numbers. The replay writes it; a second test reads it back.
if(RECK2_SORT STREQUAL "original")
    set(reck2_toy_time ${CMAKE_CURRENT_BINARY_DIR}/toy.time)
    add_test(NAME reck2_oracle_replay_time_write
        COMMAND reck2-oracle-replay --time ${reck2_toy_time} ${PROJECT_SOURCE_DIR}/tests/data/toy.trace)
    set_tests_properties(reck2_oracle_replay_time_write PROPERTIES FIXTURES_SETUP reck2_toy_time
        PASS_REGULAR_EXPRESSION "RESULT: ZERO-DIFFERENCES")
    add_test(NAME reck2_oracle_replay_time COMMAND ${CMAKE_COMMAND} -E cat ${reck2_toy_time})
    set_tests_properties(reck2_oracle_replay_time PROPERTIES FIXTURES_REQUIRED reck2_toy_time
        PASS_REGULAR_EXPRESSION "^# time: lean code[^\n]*\nroot\texecutions\tcalls\ttotal_us\tcalls_us\tscheduling_us[^\n]*\tname\n([0-9]+\t[0-9]+\t[0-9]+\t[-0-9.]+\t[-0-9.]+\t[-0-9.]+\t[-0-9.]+\t[-0-9.]+\t[^\n]*\n)+total\t[^\n]*\n# compiling every root at its structure blocks: [1-9]")
endif()

# Instances built from the compiled blocks' prototypes against their instances
# in a trace (n1-handles.md H3, H6), only in a build with RECK2_CK; in CTest on
# a hand-written trace.
if(RECK2_CK)
    add_executable(reck2-proto-check proto-check/main.cpp)
    target_link_libraries(reck2-proto-check PRIVATE reck2_ck reck2_trace_lines reck2_ck_warnings)
    add_test(NAME reck2_proto_check
        COMMAND reck2-proto-check ${PROJECT_SOURCE_DIR}/tests/data/binary_switch.trace)
    set_tests_properties(reck2_proto_check PROPERTIES
        PASS_REGULAR_EXPRESSION "instance lines 1 .*RESULT: SAME")

    # No expression below may hold a ';': CMake would split it into a list,
    # and a test passes when any one part matches.

    # Its one Binary Switch call through the real kernel (n1-handles.md H4).
    add_test(NAME reck2_oracle_replay_real
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/binary_switch.trace)
    set_tests_properties(reck2_oracle_replay_real PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Binary Switch\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different.*RESULT: ZERO-DIFFERENCES")

    # A value block through the handles (n1-handles.md H5): Threshold reads
    # three locals of its graph and writes its output, which propagates to a
    # fourth local, an item of another entry.
    add_test(NAME reck2_oracle_replay_threshold
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/threshold.trace)
    set_tests_properties(reck2_oracle_replay_threshold PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Threshold\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different.*changed 1 items of other entries.*RESULT: ZERO-DIFFERENCES")

    # The load path (n1-handles.md H7): a Counter saved at version 0x10000
    # (fn=host) is bound and sent CKM_BEHAVIORLOAD, its callback gives it the
    # old function, which then runs as its call.
    add_test(NAME reck2_oracle_replay_counter_v1
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/counter_v1.trace)
    set_tests_properties(reck2_oracle_replay_counter_v1 PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Counter\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different[^\n]*\n  run real by function: Counter 1 run, 1 same.\n.*load: 1 blocks [^\n]*fn as the line 1, not 0. callback and mask as the line 1, not 0.*RESULT: ZERO-DIFFERENCES")

    # Own state (n1-handles.md H7). Root 0: the first call parses the
    # expression into the Buffer local (the trace has only its length); a
    # nested record changes an input, so the next record reloads the whole
    # state, which must leave the parsed tree alone for the second call to
    # evaluate. Root 1: its first mirror holds the expression in local 0,
    # not what the load callback wrote, so its state is lost and its call
    # stays on the replay kernel.
    add_test(NAME reck2_oracle_replay_calculator
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/calculator.trace)
    set_tests_properties(reck2_oracle_replay_calculator PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Calculator\" [^\n]*: 3 replayed calls, 2 run real, 2 same, 0 different. kept on the replay kernel: function not listed 0, own state lost 1,.*2 blocks keep state the trace does not record, 1 lost it.*RESULT: ZERO-DIFFERENCES")

    # Parameter operations (n1-handles.md H8). Root 0: Identity copies an
    # input whose source is an Addition of two locals, so reading it
    # evaluates the operation, bound at load to the operation library's
    # function. Root 1: an Op block, whose load callback stores the function
    # of its locals' GUID (Multiplication) and which then runs it. Root 2:
    # the same Identity reading a Random operation, which draws from the C
    # runtime and so is bound to the playback function instead.
    add_test(NAME reck2_oracle_replay_operation
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/operation.trace)
    set_tests_properties(reck2_oracle_replay_operation PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Op\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different.*real: \"Identity\" [^\n]*: 2 replayed calls, 2 run real, 2 same, 0 different.*ops: 1 operations bound to the playback function, 0 to none[^\n]*1 playback evaluations, 2 operation outputs changed as the record \\(explained by a fetch. 1 by a real operation function\\), 0 not.*bound to a real operation function: CKFloatAddFloatFloat 1..*RESULT: ZERO-DIFFERENCES")

    # The same by the blocks' kernels (blocks/kernels.hpp): an input an operation computes goes through the classes.
    add_test(NAME reck2_oracle_replay_kernels
        COMMAND reck2-oracle-replay --kernels ${PROJECT_SOURCE_DIR}/tests/data/operation.trace)
    set_tests_properties(reck2_oracle_replay_kernels PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Op\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different.*kernels: 3 real calls run by a kernel, 0 by their own function[^\n]* 0 found stale.*RESULT: ZERO-DIFFERENCES")

    # The records of H9 (hand-written, values made up): the frame time of the
    # record and, different from it, that of the first Delayer's call (a dt
    # line), which the Delayer adds to its elapsed time, while a second
    # Delayer called later in the record must read the record's frame time
    # again; the call-time value of their Time to Wait, a local outside every
    # walk (s lines; its type from its X line); and the messages the owner
    # received last frame, one of which a Switch On Message waits for. All
    # three calls run real and match; the type lines carry CK's type index.
    add_test(NAME reck2_oracle_replay_time_messages
        COMMAND reck2-oracle-replay ${PROJECT_SOURCE_DIR}/tests/data/time_messages.trace)
    set_tests_properties(reck2_oracle_replay_time_messages PROPERTIES PASS_REGULAR_EXPRESSION
        "real: \"Switch On Message\" [^\n]*: 1 replayed calls, 1 run real, 1 same, 0 different.*real: \"Delayer\" [^\n]*: 2 replayed calls, 2 run real, 2 same, 0 different.*took 2 call-time values[^\n]*2 outside every walk\\). 1 owners given last frame messages. 1 calls with a frame time of their own.*type index on 2 lines of registered types: 2 equal.*RESULT: ZERO-DIFFERENCES")
endif()

add_subdirectory(x87-kernels)

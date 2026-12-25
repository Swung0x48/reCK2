# The graph runner in an engine with reCK2's script classes (sdk/engine.cmake), which run the graphs: ck_graphs.cpp,
# RECK2_OWN. Its output against tests/data/ck_graphs.expected: docs/spec/ck-graphs.md.

add_executable(ck_graphs ${CMAKE_CURRENT_LIST_DIR}/ck_graphs.cpp ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim/studio_rand.cpp)
target_include_directories(ck_graphs PRIVATE ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim)
target_compile_definitions(ck_graphs PRIVATE RECK2_OWN $<$<BOOL:${WIN32}>:NOMINMAX>)
target_compile_features(ck_graphs PRIVATE cxx_std_20)
target_link_libraries(ck_graphs PRIVATE reck2_block_link $<LINK_ONLY:reck2_engine_table> $<TARGET_NAME_IF_EXISTS:bmmo_x87_kernels>)
if(MSVC)
    # The CK headers bind string literals to char*.
    target_compile_options(ck_graphs PRIVATE /Zc:strictStrings- /utf-8 /EHsc)
endif()

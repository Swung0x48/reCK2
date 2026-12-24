# block-check: a building block's own function against its kernel, in a real engine (docs/spec/block-table.md section 6).
# Part of an engine's build with reCK2's script classes: build.py makes it, engine.cmake brings this file in.

set(BLOCK_CHECK ${CMAKE_CURRENT_LIST_DIR})
set(HOST ${CMAKE_SOURCE_DIR}/BallanceMMOServer)
set(BALLANCED ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(${BLOCK_CHECK}/../../src/blocks/CMakeLists.txt)
reck2_add_block_kernels(${BALLANCED}/BuildingBlocks ${BLOCK_CHECK}/../../src/blocks/sources.txt IN_TABLE)

add_executable(block-check EXCLUDE_FROM_ALL ${BLOCK_CHECK}/main.cpp ${BLOCK_CHECK}/world.cpp ${BLOCK_CHECK}/cases.cpp
    ${BLOCK_CHECK}/calls.cpp ${BLOCK_CHECK}/mouse.cpp ${HOST}/sim/rasterizer_stub.cpp ${HOST}/sim/studio_rand.cpp)
# The random numbers it seeds and counts are the engine's.
target_compile_options(block-check PRIVATE "$<IF:$<BOOL:${MSVC}>,/FI,SHELL:-include >${HOST}/sim/studio_rand.h")
target_include_directories(block-check PRIVATE ${HOST} ${BALLANCED}/Managers/ParameterOperations
    ${BALLANCED}/BuildingBlocks/X87Kernels)
target_link_libraries(block-check PRIVATE reck2_block_kernels BallanceMMO::BallancedHeadless)
if(MSVC)
    # The CK headers bind string literals to char*.
    target_compile_options(block-check PRIVATE /Zc:strictStrings- /utf-8 /EHsc)
    target_compile_definitions(block-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# block-check: a building block's own function against its kernel, in the real
# CK2 (docs/spec/block-table.md section 6). A project of its own, not part of
# reCK2's build: it needs the engine's sources, exported and patched as
# hosts/README.md says.
#
#   cmake -S tools/block-check -B BUILD -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
#         -DENGINE=<the patched BallanceMMO tree> -DFETCHCONTENT_SOURCE_DIR_BMMO_SDL3=<SDL>
cmake_minimum_required(VERSION 3.25)
project(block-check LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT MSVC)
    add_compile_options(-ffp-contract=off -fno-fast-math -fexcess-precision=standard)
endif()

set(ENGINE "" CACHE PATH "The engine's tree, with the patches of hosts/ck2")
if(NOT EXISTS ${ENGINE}/cmake/BallancedHeadless.cmake)
    message(FATAL_ERROR "ENGINE: no engine tree at '${ENGINE}'")
endif()
set(blocks_root ${ENGINE}/submodule/Ballanced/Source/BuildingBlocks)
include(${ENGINE}/cmake/BallancedHeadless.cmake)
bmmo_add_ballanced_headless(${ENGINE}/submodule/Ballanced engine)

include(${CMAKE_CURRENT_LIST_DIR}/../../src/blocks/CMakeLists.txt)
reck2_add_block_kernels(${blocks_root} ${CMAKE_CURRENT_LIST_DIR}/../../src/blocks/sources.txt)

add_executable(block-check main.cpp world.cpp cases.cpp calls.cpp cost.cpp
    ${ENGINE}/BallanceMMOServer/sim/null_managers.cpp ${ENGINE}/BallanceMMOServer/sim/rasterizer_stub.cpp)
target_include_directories(block-check PRIVATE ${ENGINE}/BallanceMMOServer
    ${ENGINE}/submodule/Ballanced/Source/Managers/ParameterOperations)
target_link_libraries(block-check PRIVATE reck2_block_kernels ${engine})
if(MSVC)
    target_compile_definitions(block-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

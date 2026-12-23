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

# block-check-wpo: the same program with the kernels that floor.cpp calls
# compiled into it, for the optimiser to look across files; for its mode `floor`.
set(units)
foreach(block Nop Test DoOp)
    list(APPEND units ${CMAKE_CURRENT_BINARY_DIR}/block_kernels/Logics_Behaviors_${block}_cpp.cpp)
endforeach()
add_executable(block-check)
add_executable(block-check-wpo EXCLUDE_FROM_ALL ${units})
foreach(program block-check block-check-wpo)
    target_sources(${program} PRIVATE main.cpp world.cpp cases.cpp calls.cpp links.cpp cost.cpp floor.cpp mouse.cpp
        ${ENGINE}/BallanceMMOServer/sim/rasterizer_stub.cpp)
    target_include_directories(${program} PRIVATE ${ENGINE}/BallanceMMOServer
        ${ENGINE}/submodule/Ballanced/Source/Managers/ParameterOperations ${blocks_root}/X87Kernels)
    target_link_libraries(${program} PRIVATE reck2_block_kernels ${engine})
    if(MSVC)
        target_compile_definitions(${program} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_options(${program} PRIVATE /INCREMENTAL:NO)  # else every call takes a jump more, and the times say so
    endif()
endforeach()
target_include_directories(block-check-wpo PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src/blocks
    $<TARGET_PROPERTY:reck2_kernels_Logics,INCLUDE_DIRECTORIES>)
target_compile_definitions(block-check-wpo PRIVATE $<TARGET_PROPERTY:reck2_kernels_Logics,COMPILE_DEFINITIONS>)
target_compile_options(block-check-wpo PRIVATE $<TARGET_PROPERTY:reck2_kernels_Logics,COMPILE_OPTIONS>)
set_target_properties(block-check-wpo PROPERTIES INTERPROCEDURAL_OPTIMIZATION ON)
if(MSVC)
    target_compile_options(block-check-wpo PRIVATE /Ob2)  # RelWithDebInfo inlines only what is marked inline
endif()

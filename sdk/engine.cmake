# Joins reCK2 to the headless engine's own build: engine.py gives it to the configure step as
# CMAKE_PROJECT_BallanceMMO_INCLUDE. It puts reCK2's script classes in the place of the engine's own (RECK2_OWN_CLASSES),
# with who runs scripts and the block kernels for the player, and adds the tools that run in an engine. The engine's
# sources are not touched for it.

include(${CMAKE_CURRENT_LIST_DIR}/own_classes.cmake)
option(RECK2_OWN_CLASSES "The script classes of the CK API are reCK2's own" ON)
if(RECK2_OWN_CLASSES)
    set(CK2_ENABLE_RUNTIME_SNAPSHOT ON CACHE BOOL "" FORCE)  # src/classes has its script half
    # One libx87 in the engine: the one its VxMath takes in, not the submodule.
    set(RECK2_LIBX87_DIR ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/VxMath/deps/libx87)
    add_subdirectory(${RECK2_ROOT} ${CMAKE_BINARY_DIR}/reck2 EXCLUDE_FROM_ALL)
endif()

function(reck2_join_engine)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    if(RECK2_OWN_CLASSES)
        reck2_own_script_classes()
        include(${RECK2_ROOT}/src/blocks/CMakeLists.txt)
        reck2_add_block_kernels(${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/BuildingBlocks
            ${RECK2_ROOT}/src/blocks/sources.txt IN_TABLE)
        # The table without what it is compiled with: those are the building blocks' folders and definitions.
        target_link_libraries(BallanceMMOSimTool PRIVATE reck2_block_kernels $<LINK_ONLY:reck2_engine_table>)
        include(${RECK2_ROOT}/tools/ck-graphs/own.cmake)
        include(${RECK2_ROOT}/tools/aot/CMakeLists.txt)
    endif()
    include(${RECK2_ROOT}/tools/ck-load/CMakeLists.txt)
endfunction()

# When all targets of the engine exist. A subdirectory cannot be added then any more, hence the include.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL reck2_join_engine)

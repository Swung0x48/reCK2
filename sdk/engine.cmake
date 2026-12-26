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
        # What the engine changes of the game's scripts (hosts/own/script_edits.h), for the player and for tools.
        target_link_libraries(BallanceMMOSim PUBLIC reck2_block_link)
        target_sources(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/own/script_edits.cpp)
        target_include_directories(BallanceMMOSim PUBLIC ${RECK2_ROOT}/hosts/own)
        # The player starts from a snapshot of the whole engine (hosts/snapshot).
        target_sources(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/snapshot/full_snapshot.cpp
            ${RECK2_ROOT}/hosts/snapshot/particle_systems.cpp
            ${RECK2_ROOT}/hosts/snapshot/start_file.cpp)
        target_include_directories(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/snapshot
            ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim
            ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/BuildingBlocks
            ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/BuildingBlocks/TT_DatabaseManager_RT)
        # Which engine such a snapshot is for: one of the same inputs and patches, on any machine.
        file(GLOB parts CONFIGURE_DEPENDS ${RECK2_ROOT}/sdk/patches/*.diff ${RECK2_ROOT}/hosts/ck2/*.diff)
        set(all "")
        foreach(part ${RECK2_ROOT}/sdk/inputs.txt ${RECK2_ROOT}/sdk/patches/order.txt ${RECK2_ROOT}/hosts/own/script_edits.cpp ${parts})
            file(READ ${part} text)
            string(REPLACE "\r" "" text "${text}")
            string(SHA256 text "${text}")
            string(APPEND all ${text})
        endforeach()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${parts} ${RECK2_ROOT}/sdk/patches/order.txt
            ${RECK2_ROOT}/hosts/own/script_edits.cpp)
        string(SHA256 all "${all}")
        string(SUBSTRING ${all} 0 16 all)
        set_source_files_properties(${RECK2_ROOT}/hosts/snapshot/start_file.cpp TARGET_DIRECTORY BallanceMMOSim
            PROPERTIES COMPILE_DEFINITIONS RECK2_ENGINE_KEY="${all}")
        include(${RECK2_ROOT}/tools/ck-graphs/own.cmake)
        include(${RECK2_ROOT}/tools/aot/CMakeLists.txt)
    endif()
    include(${RECK2_ROOT}/tools/ck-load/CMakeLists.txt)
endfunction()

# When all targets of the engine exist. A subdirectory cannot be added then any more, hence the include.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL reck2_join_engine)

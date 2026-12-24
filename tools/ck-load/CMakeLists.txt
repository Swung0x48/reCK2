# The program ck_load (docs/spec/load-dump.md), part of an engine's build (sdk/engine.cmake), against whichever script
# classes that build has: the other CK2 implementation's or reCK2's.

set(HOST ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim)
set(CK_LOAD ${CMAKE_CURRENT_LIST_DIR})

# The managers without a device, the rasterizer that is not there and the random numbers are the headless host's own.
add_executable(ck_load ${CK_LOAD}/main.cpp ${CK_LOAD}/dump.cpp ${CK_LOAD}/old_shapes.cpp ${CK_LOAD}/frames.cpp
    ${HOST}/null_managers.cpp ${HOST}/rasterizer_stub.cpp ${HOST}/studio_rand.cpp)
if(RECK2_OWN_CLASSES)
    target_sources(ck_load PRIVATE ${CK_LOAD}/links_own.cpp ${CK_LOAD}/snapshots.cpp)
    target_link_libraries(ck_load PRIVATE reck2_block_link)
    # The player writes the same dump of its world (--dump-objects).
    target_sources(BallanceMMOSim PRIVATE ${CK_LOAD}/dump.cpp ${CK_LOAD}/links_own.cpp)
    target_include_directories(BallanceMMOSim PRIVATE ${CK_LOAD})
else()
    target_sources(ck_load PRIVATE ${CK_LOAD}/links_ck2.cpp)
endif()
target_include_directories(ck_load PRIVATE ${HOST})
target_link_libraries(ck_load PRIVATE BallanceMMO::BallancedHeadless)
target_compile_features(ck_load PRIVATE cxx_std_20)
if(MSVC)
    # The CK headers bind string literals to char*.
    target_compile_options(ck_load PRIVATE /Zc:strictStrings- /utf-8 /EHsc)
    target_compile_definitions(ck_load PRIVATE NOMINMAX)
endif()

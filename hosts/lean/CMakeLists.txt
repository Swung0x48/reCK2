# The lean code library and its host over CK2's objects, for whoever builds a
# CK2 from source with hosts/ck2/0108, 0114 and 0118: add_subdirectory(this folder), then give
# reck2_lean_ck CK2's include directories and definitions (or link its target)
# and link it. It is the library's own sources, not a copy. The block table and
# what runs a kernel come with the target reck2_block_link (src/blocks).
add_library(reck2_lean_ck STATIC ck_host.cpp ../../src/lean/body.cpp ../../src/lean/cache.cpp
            ../../src/lean/compile.cpp)
target_include_directories(reck2_lean_ck PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
target_compile_features(reck2_lean_ck PUBLIC cxx_std_20)
target_link_libraries(reck2_lean_ck PUBLIC reck2_block_link)

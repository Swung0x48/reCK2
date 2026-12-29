# The first word of a printed script's key (key_of, print_cpp.hpp): a hash of what decides which code comes out of the
# same input, and what it means. A module printed by another version of these files does not match and is not run.
# Included by every CMakeLists that compiles print_cpp.cpp.

set(reck2_printer_text)
foreach(file IN ITEMS
        src/lean/print_cpp.cpp src/lean/layout.cpp src/lean/site_text.cpp src/lean/steps.cpp src/lean/steps.hpp src/lean/body.cpp src/lean/compile.cpp src/lean/block_table.cpp
        include/reck2/lean/print_cpp.hpp include/reck2/lean/source.hpp include/reck2/lean/body.hpp include/reck2/lean/code.hpp
        include/reck2/lean/block_table.hpp include/reck2/lean/kernel_call.hpp
        include/reck2/lean/native.hpp include/reck2/lean/native_steps.hpp
        include/reck2/blocks/site_view.hpp include/reck2/blocks/site_view.inc)
    cmake_path(SET file NORMALIZE ${CMAKE_CURRENT_LIST_DIR}/../../${file})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(READ ${file} text)
    string(REPLACE "\r" "" text "${text}")  # one hash for a checkout with either line end
    string(APPEND reck2_printer_text "${text}")
endforeach()
string(SHA256 reck2_printer_hash "${reck2_printer_text}")
string(SUBSTRING ${reck2_printer_hash} 0 8 reck2_printer_hash)
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/print_cpp.cpp PROPERTIES
    COMPILE_DEFINITIONS RECK2_PRINTER_REVISION=0x${reck2_printer_hash}u)

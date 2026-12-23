# x87 instructions against the software model (docs/measurements/x87-vendors.md). Nothing here is part of reCK2 or of
# the default build: build the target x87_vendors by name, with GCC or Clang, on the processor to be measured.
if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    add_executable(x87_vendors EXCLUDE_FROM_ALL vendors.cpp)
    target_link_libraries(x87_vendors PRIVATE libx87::x87 reck2_bochs_upstream pthread)
    set_target_properties(x87_vendors PROPERTIES CXX_EXTENSIONS ON)
endif()

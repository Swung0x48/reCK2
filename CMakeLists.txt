cmake_minimum_required(VERSION 3.25)

project(reCK2 VERSION 0.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The project has no third-party code, so every target builds with warnings as
# errors. Pass --compile-no-warning-as-error to cmake to turn this off locally.
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)

# Strict warnings, linked into every target of the project.
add_library(reck2_warnings INTERFACE)
if(MSVC)
    target_compile_options(reck2_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
else()
    target_compile_options(reck2_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow)
endif()

add_library(reck2
    src/codec/binary.cpp
    src/codec/text.cpp
    src/interp/interpreter.cpp
    src/interp/kernel.cpp
    src/program/classes.cpp
    src/program/edit.cpp
    src/program/program.cpp
    src/state/mirror.cpp
    src/state/store.cpp
    src/value/types.cpp
    src/value/values.cpp
)
target_include_directories(reck2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(reck2 PRIVATE reck2_warnings)

enable_testing()
add_subdirectory(tests)
add_subdirectory(tools)

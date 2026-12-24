# An engine with reCK2's script classes (sdk/engine.cmake), and block-check in its build. build.py gives this to the
# configure step in the place of sdk/engine.cmake.
include(${CMAKE_CURRENT_LIST_DIR}/../../sdk/engine.cmake)
set(BLOCK_CHECK ${CMAKE_CURRENT_LIST_DIR})
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL include ${BLOCK_CHECK}/CMakeLists.txt)

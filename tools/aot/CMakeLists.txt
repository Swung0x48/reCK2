# The program reck2_aot (docs/spec/native-code.md section 4), part of an engine's build with reCK2's script classes
# (sdk/engine.cmake).

set(HOST ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim)
set(BALLANCED ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source)

reck2_module_kit(${BALLANCED}/BuildingBlocks ${BALLANCED}/Managers/ParameterOperations/ParameterOperationFunctions.cpp
    ${CMAKE_BINARY_DIR}/reck2-sdk ${BALLANCED}/VxMath/include ${BALLANCED}/BuildingBlocks/X87Kernels
    ${BALLANCED}/BuildingBlocks/physics_RT/ivp/ivp_utility)

# The host's library has the changes that the player makes to the game's scripts, and the managers without a device. The
# rasterizer that is not there and the random numbers have to be objects of the program itself: the libraries that call
# them come after the host's, and GNU's linker does not go back to it.
add_executable(reck2_aot ${CMAKE_CURRENT_LIST_DIR}/main.cpp ${CMAKE_CURRENT_LIST_DIR}/make.cpp ${CMAKE_CURRENT_LIST_DIR}/game.cpp
    ${HOST}/rasterizer_stub.cpp ${HOST}/studio_rand.cpp)
target_include_directories(reck2_aot PRIVATE ${HOST})
target_compile_definitions(reck2_aot PRIVATE RECK2_MODULE_KIT="${RECK2_MODULE_KIT}/module_$<CONFIG>.rsp"
    RECK2_MODULE_COMPILER="${CMAKE_CXX_COMPILER}")
target_compile_features(reck2_aot PRIVATE cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(reck2_aot PRIVATE BallanceMMOSim reck2_engine_table reck2_block_kernels Threads::Threads)
if(MSVC)
    # The CK headers bind string literals to char*.
    target_compile_options(reck2_aot PRIVATE /Zc:strictStrings- /utf-8 /EHsc)
    target_compile_definitions(reck2_aot PRIVATE NOMINMAX)
endif()

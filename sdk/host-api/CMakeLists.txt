# These headers can be installed without configuring the engine or its dependencies.
cmake_minimum_required(VERSION 3.25)
project(reCK2HostAPI LANGUAGES NONE)

foreach(name IN ITEMS CKBehaviorRuntime.h CKSnapshotManager.h)
    set(header "${CMAKE_CURRENT_LIST_DIR}/../../include/reck2/${name}")
    configure_file("${header}" include/reck2/${name} COPYONLY)
    install(FILES "${header}" DESTINATION include/reck2)
endforeach()
add_library(reck2_host_api INTERFACE)
add_library(reCK2::HostAPI ALIAS reck2_host_api)
set_target_properties(reck2_host_api PROPERTIES EXPORT_NAME HostAPI)
target_include_directories(reck2_host_api INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
    "$<INSTALL_INTERFACE:include>")
target_compile_definitions(reck2_host_api INTERFACE RECK2_HOST_API_AVAILABLE=1)

install(TARGETS reck2_host_api EXPORT HostAPI)
install(EXPORT HostAPI FILE reCK2Config.cmake NAMESPACE reCK2:: DESTINATION lib/cmake/reCK2)

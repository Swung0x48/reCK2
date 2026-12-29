# A CK-only host, built against either engine. The adapter is one optional unit.
add_executable(ck_runtime EXCLUDE_FROM_ALL ${CMAKE_CURRENT_LIST_DIR}/main.cpp
    ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim/studio_rand.cpp)
target_compile_features(ck_runtime PRIVATE cxx_std_20)
target_link_libraries(ck_runtime PRIVATE CK2Static)
if(CK_ENABLE_SCRIPT_ADAPTER)
    target_sources(ck_runtime PRIVATE ${CMAKE_CURRENT_LIST_DIR}/adapter.cpp)
    target_link_libraries(ck_runtime PRIVATE reCK2::HostAPI)
    target_compile_definitions(ck_runtime PRIVATE CK_ENABLE_SCRIPT_ADAPTER=1)
endif()

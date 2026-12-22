cmake_minimum_required(VERSION 3.20)
# Several consumers may carry their own checkout in the same build.
if (TARGET libx87::x87)
    return()
endif ()

project(libx87 VERSION 0.1.0 LANGUAGES C)

# Detect whether libx87 is the top-level project.
if (CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(LIBX87_IS_TOP_LEVEL ON)
else ()
    set(LIBX87_IS_TOP_LEVEL OFF)
endif ()

option(LIBX87_INSTALL "Generate libx87 installation rules" ${LIBX87_IS_TOP_LEVEL})
option(LIBX87_BUILD_TESTS "Build libx87 unit tests" ${LIBX87_IS_TOP_LEVEL})
option(LIBX87_ENABLE_LTO "Enable release LTO on Apple and MSVC toolchains" ON)

include(GNUInstallDirs)

add_library(libx87 STATIC
    src/ext80.c
    src/trans.c
    src/state.c
)
add_library(libx87::x87 ALIAS libx87)

target_compile_features(libx87 PRIVATE c_std_11)
target_include_directories(libx87 PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
set_target_properties(libx87 PROPERTIES
    EXPORT_NAME x87
    OUTPUT_NAME x87
    C_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
)

if (MSVC)
    target_compile_options(libx87 PRIVATE /W4 /WX /fp:strict)
else ()
    target_compile_options(libx87 PRIVATE
        -Wall -Wextra -Wpedantic -Werror
        -Wconversion -Wshadow -Wdouble-promotion
        -ffp-contract=off -fno-fast-math
    )
    target_link_libraries(libx87 PUBLIC m)
endif ()

# Enable Release IPO only where linkers read LTO objects from static archives
# when linked into non-LTO consumers (ld64 on Apple, MSVC link).
if (LIBX87_ENABLE_LTO AND (APPLE OR MSVC))
    include(CheckIPOSupported)
    check_ipo_supported(RESULT LIBX87_IPO_SUPPORTED LANGUAGES C)
    if (LIBX87_IPO_SUPPORTED)
        set_target_properties(libx87 PROPERTIES
            INTERPROCEDURAL_OPTIMIZATION_RELEASE ON
        )
    endif ()
endif ()

include(CMakePackageConfigHelpers)
configure_package_config_file(cmake/libx87-config.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/libx87-config.cmake"
    INSTALL_DESTINATION lib/cmake/libx87
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/libx87-config-version.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
export(TARGETS libx87 NAMESPACE libx87::
    FILE "${CMAKE_CURRENT_BINARY_DIR}/libx87-targets.cmake"
)

if (LIBX87_INSTALL)
    if (NOT MSVC)
        set(LIBX87_PC_LIBS_PRIVATE "-lm")
    else ()
        set(LIBX87_PC_LIBS_PRIVATE "")
    endif ()
    # Derive paths from the installed .pc, including multiarch libdirs.
    file(RELATIVE_PATH LIBX87_PC_PREFIX "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig"
         "${CMAKE_INSTALL_PREFIX}")
    string(REGEX REPLACE "/$" "" LIBX87_PC_PREFIX "${LIBX87_PC_PREFIX}")
    foreach (dir LIBDIR INCLUDEDIR)
        if (IS_ABSOLUTE "${CMAKE_INSTALL_${dir}}")
            set(LIBX87_PC_${dir} "${CMAKE_INSTALL_${dir}}")
        else ()
            set(LIBX87_PC_${dir} "\${prefix}/${CMAKE_INSTALL_${dir}}")
        endif ()
    endforeach ()
    configure_file(cmake/libx87.pc.in "${CMAKE_CURRENT_BINARY_DIR}/libx87.pc" @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/libx87.pc"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
    )
    install(TARGETS libx87 EXPORT libx87-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT libx87-targets
        NAMESPACE libx87::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libx87
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/libx87-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/libx87-config-version.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libx87
    )
    install(FILES LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/libx87
    )
endif ()

if (LIBX87_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif ()

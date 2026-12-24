cmake_minimum_required(VERSION 3.16)

project(ilcde
    VERSION 2.0.0
    DESCRIPTION "High-performance C++17 log processing, deduplication, and compression engine"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_SHARED_LIBS "Build ilcde_core as a shared library" OFF)
option(ILCDE_BUILD_CLI "Build the ilcde CLI executable" ON)
option(ILCDE_BUILD_TESTS "Build automated test and benchmark targets" ON)
option(ILCDE_BUILD_EXAMPLES "Build consumer example application" ON)

# -------------------- Core Library Target --------------------
set(ILCDE_CORE_SOURCES
    src/binary_format.cpp
    src/deduplicator.cpp
    src/engine.cpp
    src/input_handler.cpp
    src/ir_serializer.cpp
    src/log_record.cpp
    src/lz77.cpp
    src/preprocessor.cpp
    src/streaming_processor.cpp
)

add_library(ilcde_core ${ILCDE_CORE_SOURCES})
add_library(ilcde::ilcde_core ALIAS ilcde_core)

target_include_directories(ilcde_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(ilcde_core PUBLIC cxx_std_17)

if(MSVC)
    target_compile_options(ilcde_core PRIVATE /W4 /WX)
else()
    target_compile_options(ilcde_core PRIVATE -Wall -Wextra -Werror)
endif()

set_target_properties(ilcde_core PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
    EXPORT_NAME ilcde_core
)

# -------------------- CLI Executable --------------------
if(ILCDE_BUILD_CLI)
    add_executable(ilcde
        src/main.cpp
        src/cli_app.cpp
        src/benchmark.cpp
        src/console_menu.cpp
    )
    target_link_libraries(ilcde PRIVATE ilcde_core)
    if(MSVC)
        target_compile_options(ilcde PRIVATE /W4 /WX)
    else()
        target_compile_options(ilcde PRIVATE -Wall -Wextra -Werror)
    endif()
endif()

# -------------------- Consumer Example --------------------
if(ILCDE_BUILD_EXAMPLES)
    add_executable(ilcde_consumer_example examples/consumer_example.cpp)
    target_link_libraries(ilcde_consumer_example PRIVATE ilcde_core)
endif()

# -------------------- Tests & Benchmarks --------------------
if(ILCDE_BUILD_TESTS)
    enable_testing()

    add_executable(ilcde_tests tests/test_ds.cpp)
    target_link_libraries(ilcde_tests PRIVATE ilcde_core)
    add_test(NAME ds_tests COMMAND ilcde_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_phase2 tests/test_phase2.cpp)
    target_link_libraries(test_phase2 PRIVATE ilcde_core)
    add_test(NAME phase2_tests COMMAND test_phase2 WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_phase3 tests/test_phase3.cpp)
    target_link_libraries(test_phase3 PRIVATE ilcde_core)
    add_test(NAME phase3_tests COMMAND test_phase3 WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_streaming tests/test_streaming.cpp)
    target_link_libraries(test_streaming PRIVATE ilcde_core)
    add_test(NAME streaming_tests COMMAND test_streaming WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(test_system
        tests/test_system.cpp
        src/cli_app.cpp
        src/benchmark.cpp
        src/console_menu.cpp
    )
    target_link_libraries(test_system PRIVATE ilcde_core)
    add_test(NAME system_tests COMMAND test_system WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(bench_algorithms tests/bench_algorithms.cpp)
    target_link_libraries(bench_algorithms PRIVATE ilcde_core)
endif()

# -------------------- Installation & Package Export --------------------
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS ilcde_core
    EXPORT ilcdeTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(ILCDE_BUILD_CLI)
    install(TARGETS ilcde
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()

install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
)

install(EXPORT ilcdeTargets
    FILE ilcdeTargets.cmake
    NAMESPACE ilcde::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ilcde
)

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ilcdeConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/ilcdeConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ilcde
)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/ilcdeConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/ilcdeConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/ilcdeConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ilcde
)

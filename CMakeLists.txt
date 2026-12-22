cmake_minimum_required(VERSION 3.16)

project(openhash VERSION 2.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(OPENHASH_BUILD_TESTS_DEFAULT ON)
else()
    set(OPENHASH_BUILD_TESTS_DEFAULT OFF)
endif()

option(OPENHASH_BUILD_TESTS "Build the openhash test suite" ${OPENHASH_BUILD_TESTS_DEFAULT})
option(OPENHASH_BUILD_STRESS "Build the long-running randomized stress test" OFF)
option(OPENHASH_BUILD_BENCHMARKS "Build the benchmark runner" OFF)
option(OPENHASH_BUILD_FUZZER "Build the libFuzzer harness (requires Clang)" OFF)
option(OPENHASH_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

function(openhash_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(OPENHASH_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(OPENHASH_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

add_library(openhash STATIC hashmap.c)
add_library(openhash::openhash ALIAS openhash)
target_compile_features(openhash PUBLIC c_std_11)
target_include_directories(openhash
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
set_target_properties(openhash PROPERTIES
    PUBLIC_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/hashmap.h"
)
openhash_enable_warnings(openhash)

add_executable(openhash_demo main.c)
set_target_properties(openhash_demo PROPERTIES OUTPUT_NAME openhash)
target_compile_features(openhash_demo PRIVATE c_std_11)
target_link_libraries(openhash_demo PRIVATE openhash)
openhash_enable_warnings(openhash_demo)

if(OPENHASH_BUILD_TESTS)
    enable_testing()

    add_executable(test_hashmap tests/test_hashmap.c hashmap.c)
    target_compile_features(test_hashmap PRIVATE c_std_11)
    target_compile_definitions(test_hashmap PRIVATE OPENHASH_TESTING)
    target_include_directories(test_hashmap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    openhash_enable_warnings(test_hashmap)
    add_test(NAME hashmap_internal COMMAND test_hashmap)

    add_executable(test_hashmap_api tests/test_hashmap_api.c)
    target_compile_features(test_hashmap_api PRIVATE c_std_11)
    target_link_libraries(test_hashmap_api PRIVATE openhash)
    openhash_enable_warnings(test_hashmap_api)
    add_test(NAME hashmap_api COMMAND test_hashmap_api)

    add_executable(test_fuzz_decode tests/test_fuzz_decode.c)
    target_compile_features(test_fuzz_decode PRIVATE c_std_11)
    target_include_directories(test_fuzz_decode PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    openhash_enable_warnings(test_fuzz_decode)
    add_test(NAME hashmap_fuzz_decode COMMAND test_fuzz_decode)

    if(OPENHASH_BUILD_STRESS)
        add_executable(test_hashmap_stress tests/stress_hashmap.c)
        target_compile_features(test_hashmap_stress PRIVATE c_std_11)
        target_link_libraries(test_hashmap_stress PRIVATE openhash)
        openhash_enable_warnings(test_hashmap_stress)
        add_test(NAME hashmap_stress COMMAND test_hashmap_stress)
    endif()
endif()

if(OPENHASH_BUILD_BENCHMARKS)
    add_executable(openhash_bench bench/bench_hashmap.c)
    target_compile_features(openhash_bench PRIVATE c_std_11)
    target_link_libraries(openhash_bench PRIVATE openhash)
    openhash_enable_warnings(openhash_bench)
    if(OPENHASH_BUILD_TESTS)
        add_test(NAME openhash_bench_smoke COMMAND openhash_bench 1)
    endif()
endif()

if(OPENHASH_BUILD_FUZZER)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "OPENHASH_BUILD_FUZZER requires Clang")
    endif()
    add_executable(fuzz_hashmap fuzz/fuzz_hashmap.c hashmap.c)
    target_compile_features(fuzz_hashmap PRIVATE c_std_11)
    target_compile_definitions(fuzz_hashmap PRIVATE OPENHASH_TESTING)
    target_include_directories(fuzz_hashmap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(fuzz_hashmap PRIVATE
        -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer
    )
    target_link_options(fuzz_hashmap PRIVATE
        -fsanitize=fuzzer,address,undefined
    )
    openhash_enable_warnings(fuzz_hashmap)
endif()

install(TARGETS openhash
    EXPORT openhashTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

set(OPENHASH_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/openhash")

install(EXPORT openhashTargets
    FILE openhashTargets.cmake
    NAMESPACE openhash::
    DESTINATION ${OPENHASH_CMAKE_INSTALL_DIR}
)

configure_package_config_file(
    cmake/openhashConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/openhashConfig.cmake"
    INSTALL_DESTINATION ${OPENHASH_CMAKE_INSTALL_DIR}
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/openhashConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/openhashConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/openhashConfigVersion.cmake"
    DESTINATION ${OPENHASH_CMAKE_INSTALL_DIR}
)

cmake_minimum_required(VERSION 3.16)
project(openhash_consumer LANGUAGES C CXX)

find_package(openhash 2.0 CONFIG REQUIRED)

add_executable(openhash_c_consumer main.c)
target_compile_features(openhash_c_consumer PRIVATE c_std_11)
target_link_libraries(openhash_c_consumer PRIVATE openhash::openhash)

add_executable(openhash_cpp_consumer main.cpp)
target_compile_features(openhash_cpp_consumer PRIVATE cxx_std_11)
target_link_libraries(openhash_cpp_consumer PRIVATE openhash::openhash)

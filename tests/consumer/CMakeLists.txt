# A project that uses Swelter the way a user would: installed with cmake --install and found with
# find_package. The CI builds it to check the CMake package and that Swelter compiles without
# exceptions (D-12). It is not part of the main project.
#
#   cmake -S tests/consumer -B build/consumer -DCMAKE_PREFIX_PATH=<Swelter install dir>
cmake_minimum_required(VERSION 3.21)
project(SwelterConsumer LANGUAGES CXX)

find_package(Swelter 0.1 REQUIRED)

option(CONSUMER_NO_EXCEPTIONS "Build without exceptions" ON)

if(MSVC AND CONSUMER_NO_EXCEPTIONS)
    # CMake adds /EHsc by default: it is removed, so it doesn't clash with /EHs-c-.
    string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE Swelter::Swelter)

if(MSVC)
    target_compile_options(consumer PRIVATE /W4 /WX)
    if(CONSUMER_NO_EXCEPTIONS)
        target_compile_options(consumer PRIVATE /EHs-c-)
        target_compile_definitions(consumer PRIVATE _HAS_EXCEPTIONS=0)
    endif()
else()
    target_compile_options(consumer PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(CONSUMER_NO_EXCEPTIONS)
        target_compile_options(consumer PRIVATE -fno-exceptions)
    endif()
endif()

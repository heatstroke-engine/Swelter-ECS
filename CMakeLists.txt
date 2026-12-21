# =========================================================================
# 1) HEADER: minimum CMake version and project data.
#    project() also sets PROJECT_VERSION, PROJECT_IS_TOP_LEVEL, etc.
# =========================================================================
cmake_minimum_required(VERSION 3.21)   # 3.21: PROJECT_IS_TOP_LEVEL

# The version is only written in swelter/version.hpp: it is read from that header here, so the
# C++ macros and the CMake package (find_package) never disagree.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/code/ecs/include/swelter/version.hpp" SWELTER_VERSION_LINES
     REGEX "^#define SWELTER_VERSION_(MAJOR|MINOR|PATCH) ")
foreach(part MAJOR MINOR PATCH)
    string(REGEX MATCH "SWELTER_VERSION_${part} +([0-9]+)" _ "${SWELTER_VERSION_LINES}")
    # Saved before the check: if(... MATCHES ...) also overwrites CMAKE_MATCH_1.
    set(SWELTER_VERSION_${part} "${CMAKE_MATCH_1}")
    if(NOT SWELTER_VERSION_${part} MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Could not read SWELTER_VERSION_${part} from swelter/version.hpp")
    endif()
endforeach()

project(Swelter
    VERSION ${SWELTER_VERSION_MAJOR}.${SWELTER_VERSION_MINOR}.${SWELTER_VERSION_PATCH}
    DESCRIPTION "Archetype-based Entity Component System in C++23"
    HOMEPAGE_URL "https://github.com/heatstroke-engine/Swelter-ECS"
    LANGUAGES CXX   # this project only uses C++ (no C)
)

include(FetchContent)               # Google Benchmark and EnTT, only for the benchmarks
include(GNUInstallDirs)             # standard install paths (include/, lib/...)
include(CMakePackageConfigHelpers)  # SwelterConfig.cmake and SwelterConfigVersion.cmake

# =========================================================================
# 2) C++ STANDARD AND COMPILER FLAGS
#    They only apply to the targets of this project (sandbox, tests, benchmarks).
#    Nothing is imposed on whoever uses Swelter: the library only requires
#    C++23, through target_compile_features (section 3).
# =========================================================================
set(CMAKE_CXX_STANDARD 23)             # <- C++ version (17, 20, 23...)
set(CMAKE_CXX_STANDARD_REQUIRED ON)    # fail if the compiler doesn't support it
set(CMAKE_CXX_EXTENSIONS OFF)          # plain -std=c++23, not -std=gnu++23

# Swelter doesn't use exceptions (D-12), but the project is built with the default flags, the way
# most users will build it, so the benchmarks measure that configuration. Compiling with
# -fno-exceptions is checked separately.
set(SWELTER_PROJECT_FLAGS "")
if(MSVC)
    list(APPEND SWELTER_PROJECT_FLAGS /W4)
else()
    list(APPEND SWELTER_PROJECT_FLAGS -Wall -Wextra -Wpedantic)
endif()

# Example of how to add your own flags:
# list(APPEND SWELTER_PROJECT_FLAGS -march=native)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # writes compile_commands.json (code completion in editors)
endif()

# =========================================================================
# 3) THE LIBRARY
#    Header-only (INTERFACE: nothing to compile or link).
#    Everything is in code/ecs/include: swelter.hpp and the swelter/ folder.
#    Users link Swelter::Swelter, the same with add_subdirectory,
#    FetchContent or find_package.
# =========================================================================
add_library(swelter INTERFACE)
add_library(Swelter::Swelter ALIAS swelter)

# BUILD_INTERFACE: the path inside the repository. INSTALL_INTERFACE: the path once installed.
target_include_directories(swelter INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/code/ecs/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

# The only requirement for whoever uses Swelter: C++23.
target_compile_features(swelter INTERFACE cxx_std_23)

# Once installed, the exported target is called Swelter::Swelter (NAMESPACE + EXPORT_NAME).
set_target_properties(swelter PROPERTIES EXPORT_NAME Swelter)

# With MinGW, the executables of this project link the C++ runtime statically, so they don't
# need libstdc++-6.dll / libgcc_s_*.dll to run outside the MSYS2 terminal.
# It goes on the executables and not on the library (a library must not decide how the user's
# program is linked), and only when this is the main project. add_link_options affects the
# targets created after it, so it has to come before the add_executable calls.
if(MINGW AND PROJECT_IS_TOP_LEVEL)
    add_link_options(-static-libgcc -static-libstdc++ -static)
endif()

# =========================================================================
# 4) OPTIONS
#    The sandbox and the tests are only built by default when Swelter is the
#    main project: whoever adds it with add_subdirectory or FetchContent only
#    gets the library. The benchmarks are always turned on by hand (bench presets).
# =========================================================================
option(SWELTER_BUILD_SANDBOX "Build the sandbox executable" ${PROJECT_IS_TOP_LEVEL})
option(SWELTER_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(SWELTER_BUILD_BENCHMARKS "Build the Google Benchmark executables of Swelter" OFF)
option(SWELTER_BUILD_ENTT_BENCHMARKS "Build the Google Benchmark executable of EnTT" OFF)
option(SWELTER_INSTALL "Generate the install rules (cmake --install)" ${PROJECT_IS_TOP_LEVEL})

# =========================================================================
# 5) SANDBOX
#    target_link_libraries connects it to Swelter::Swelter: it gets its
#    include directories and the C++23 requirement.
# =========================================================================
if(SWELTER_BUILD_SANDBOX)
    add_executable(hsecs_sandbox sandbox/main.cpp)
    target_link_libraries(hsecs_sandbox PRIVATE Swelter::Swelter)
    target_compile_options(hsecs_sandbox PRIVATE ${SWELTER_PROJECT_FLAGS})
endif()

# =========================================================================
# 6) UNIT TESTS
#    One executable with every test (tests/). Each file is a suite; a new
#    file has to be listed here.
#    Run it directly (hsecs_tests [filter]) or with ctest.
# =========================================================================
if(SWELTER_BUILD_TESTS)
    add_executable(hsecs_tests
        tests/main.cpp
        tests/test.hpp
        tests/common.hpp
        tests/test_storage.cpp
        tests/test_world.cpp
        tests/test_typetraits.cpp
        tests/test_query.cpp
        tests/test_commandbuffer.cpp
        tests/test_schedule.cpp
        tests/test_singleton.cpp
        tests/test_job_system.cpp
        tests/test_registry.cpp
    )
    target_link_libraries(hsecs_tests PRIVATE Swelter::Swelter)
    target_compile_options(hsecs_tests PRIVATE ${SWELTER_PROJECT_FLAGS})

    # The tests use the debug* accessors and the assertions of the ECS, so they are always
    # built with SWELTER_DEBUG=1, also in Release (Release tests the optimized code).
    target_compile_definitions(hsecs_tests PRIVATE SWELTER_DEBUG=1 PRIVATE SWELTER_TEST=1)

    enable_testing()
    add_test(NAME swelter_tests COMMAND hsecs_tests)
endif()

# =========================================================================
# 7) BENCHMARKS (D-01)
# =========================================================================
if(SWELTER_BUILD_BENCHMARKS OR SWELTER_BUILD_ENTT_BENCHMARKS)
    FetchContent_Declare(googlebenchmark GIT_REPOSITORY "https://github.com/google/benchmark.git" GIT_TAG v1.10.0 GIT_SHALLOW true)
    # Don't build the tests of Google Benchmark itself
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googlebenchmark)
endif()

# One executable per chunk size, to compare them (D-05)
set(SWELTER_BENCHMARK_EXECUTABLES hsecs_benchmarks hsecs_benchmarks_32 hsecs_benchmarks_64)

if(SWELTER_BUILD_BENCHMARKS)
    foreach(executable_name ${SWELTER_BENCHMARK_EXECUTABLES})
        add_executable(${executable_name} benchmarks/benchmarks.cpp
            benchmarks/benchmarks.hpp benchmarks/bench_main.hpp)
        target_link_libraries(${executable_name} PRIVATE Swelter::Swelter)
        target_link_libraries(${executable_name} PRIVATE benchmark::benchmark)
        if(executable_name STREQUAL "hsecs_benchmarks")
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=16)
        elseif(executable_name STREQUAL "hsecs_benchmarks_32")
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=32)
        else()
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=64)
        endif()
        target_compile_options(${executable_name} PRIVATE ${SWELTER_PROJECT_FLAGS})
    endforeach()
endif()

if(SWELTER_BUILD_ENTT_BENCHMARKS)
    # SYSTEM: EnTT headers are treated as system headers, so our -Wall -Wextra -Wpedantic don't warn about them
    FetchContent_Declare(entt GIT_REPOSITORY "https://github.com/skypjack/entt.git" GIT_TAG v4.0.0 GIT_SHALLOW true SYSTEM)
    FetchContent_MakeAvailable(entt)
    add_executable(entt_benchmarks benchmarks/enttbenchmarks.cpp
        benchmarks/enttbenchmarks.hpp benchmarks/bench_main.hpp)
    target_link_libraries(entt_benchmarks PRIVATE benchmark::benchmark)
    target_link_libraries(entt_benchmarks PRIVATE EnTT::EnTT)
    target_compile_options(entt_benchmarks PRIVATE ${SWELTER_PROJECT_FLAGS})
    # Links the static MinGW runtime like hsecs_benchmarks, through the add_link_options of section 3.
endif()

# =========================================================================
# 8) INSTALL
#    cmake --install copies the headers and a CMake package, so another
#    project can do:
#        find_package(Swelter 0.1 REQUIRED)
#        target_link_libraries(my_game PRIVATE Swelter::Swelter)
# =========================================================================
if(SWELTER_INSTALL)
    set(SWELTER_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/Swelter")   # where find_package looks

    # The headers: the content of code/ecs/include goes to <prefix>/include.
    install(DIRECTORY code/ecs/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    # The target, exported to SwelterTargets.cmake with the name Swelter::Swelter.
    install(TARGETS swelter EXPORT SwelterTargets)
    install(EXPORT SwelterTargets
        NAMESPACE Swelter::
        DESTINATION ${SWELTER_CMAKE_DIR}
    )

    # SwelterConfig.cmake: what find_package reads. It only includes SwelterTargets.cmake.
    configure_package_config_file(cmake/SwelterConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfig.cmake"
        INSTALL_DESTINATION ${SWELTER_CMAKE_DIR}
    )

    # SwelterConfigVersion.cmake: which requested versions this one accepts.
    # SameMinorVersion: in 0.x a new minor version may break the API, so 0.1.* only matches 0.1.
    # ARCH_INDEPENDENT: header-only, the same for 32 and 64 bits.
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion
        ARCH_INDEPENDENT
    )

    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfigVersion.cmake"
        DESTINATION ${SWELTER_CMAKE_DIR}
    )
endif()

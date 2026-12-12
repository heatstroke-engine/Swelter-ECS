#pragma once
#include <benchmark/benchmark.h>

#include <string>

/*
    main shared by every benchmark executable: the same as BENCHMARK_MAIN(), but it also writes
    the compiler to the "context" of the json, so every result says how it was built.
    It must not include any ECS, so Swelter and EnTT share it.
*/

inline std::string compilerName()
{
#if defined(__clang__)
    // __clang_version__ also has the URL and hash of the LLVM repository: only major.minor.patch.
    // clang-cl defines _MSC_VER too (it uses the Microsoft standard library), so it is checked first
    const std::string version = std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__) + "." + std::to_string(__clang_patchlevel__);
    #if defined(_MSC_VER)
        return "Clang " + version + " (clang-cl)";
    #else
        return "Clang " + version;
    #endif
#elif defined(__GNUC__)
    return std::string("GCC ") + __VERSION__;
#elif defined(_MSC_VER)
    // _MSC_FULL_VER is MMmmBBBBB (e.g. 195237029): shown as major.minor.build (19.52.37029)
    return "MSVC " + std::to_string(_MSC_FULL_VER / 10000000) + "." + std::to_string(_MSC_FULL_VER / 100000 % 100) + "." + std::to_string(_MSC_FULL_VER % 100000);
#else
    return "unknown";
#endif
}

#define BENCHMARK_MAIN_WITH_COMPILER()                                    \
    int main(int argc, char** argv)                                       \
    {                                                                     \
        benchmark::AddCustomContext("compiler", compilerName());          \
        benchmark::Initialize(&argc, argv);                               \
        if (benchmark::ReportUnrecognizedArguments(argc, argv))           \
        {                                                                 \
            return 1;                                                     \
        }                                                                 \
        benchmark::RunSpecifiedBenchmarks();                              \
        benchmark::Shutdown();                                            \
        return 0;                                                         \
    }

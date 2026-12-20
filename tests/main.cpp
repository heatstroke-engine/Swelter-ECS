/**
 * @file main.cpp
 * @brief Runner of the Swelter tests: runs every registered test and prints the results.
 *
 * Usage: `hsecs_tests [filter]`. With a filter, only the tests whose "Suite.Name" contains it run.
 * Returns 0 if every check passed and 1 otherwise, so CTest and CI can use it.
 */

#ifdef _MSC_VER
    #define _CRT_SECURE_NO_WARNINGS     // std::getenv is fine here: MSVC would warn that it "may be unsafe"
#endif

#include "test.hpp"

#include <swelter/assert.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
        #define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
    #endif
#else
    #include <unistd.h>
#endif

namespace
{
    // Order of the suites: from the lowest layer up, so a failure in the storage shows first.
    // Storage also has to run first because its chunk pool counters assume an unused pool.
    // A suite that is not listed runs after these ones.
    constexpr std::array<std::string_view, 8> SUITE_ORDER = { "Storage", "World", "Query", "CommandBuffer", "Schedule", "Singleton", "JobSystem", "Registry" };

    struct TestCase
    {
        const char* suite;
        const char* name;
        SwelterTest::TestFunction function;
    };

    struct Failure
    {
        std::string location;
        std::string expression;
        std::string message;
    };

    struct Result
    {
        std::string name;
        std::size_t checks{ 0 };
        std::vector<Failure> failures;
    };

    // Function-local static: it exists before the first TEST registers itself, whatever the order
    // in which the test files are initialized.
    std::vector<TestCase>& registry()
    {
        static std::vector<TestCase> tests;
        return tests;
    }

    Result* current = nullptr;          // Test that is running, nullptr outside a test
    std::vector<Result> failed;         // Tests with at least one failed check
    std::size_t total_checks{ 0 };
    std::size_t total_failed_checks{ 0 };
    std::size_t tests_run{ 0 };
    bool colors = false;

    const char* green() { return colors ? "\x1b[32m" : ""; }
    const char* red() { return colors ? "\x1b[31m" : ""; }
    const char* bold() { return colors ? "\x1b[1m" : ""; }
    const char* reset() { return colors ? "\x1b[0m" : ""; }

    // ANSI colors only on a real console. On Windows they have to be enabled first.
    bool enableColors()
    {
        if (std::getenv("NO_COLOR") != nullptr)
        {
            return false;
        }
        #ifdef _WIN32
            HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
            DWORD mode = 0;
            if (out == INVALID_HANDLE_VALUE || !GetConsoleMode(out, &mode))
            {
                return false;           // Not a console: redirected to a file or a pipe
            }
            return SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
        #else
            return isatty(fileno(stdout)) != 0;
        #endif
    }

    // The path from the tests folder on: "tests/test_world.cpp" instead of the absolute path
    std::string shortPath(std::string_view path)
    {
        for (const std::string_view folder : { "tests/", "tests\\" })
        {
            const std::size_t pos = path.rfind(folder);
            if (pos != std::string_view::npos)
            {
                std::string result{ path.substr(pos) };
                std::ranges::replace(result, '\\', '/');
                return result;
            }
        }
        return std::string{ path };
    }

    std::size_t suiteRank(std::string_view suite)
    {
        const auto it = std::ranges::find(SUITE_ORDER, suite);
        return static_cast<std::size_t>(std::distance(SUITE_ORDER.begin(), it));
    }

    void printFailures(const Result& result)
    {
        for (const Failure& f : result.failures)
        {
            std::cout << red() << "         " << f.location << ": CHECK(" << f.expression << ")";
            if (!f.message.empty())
            {
                std::cout << " \"" << f.message << "\"";
            }
            std::cout << reset() << '\n';
        }
    }

    void printSummary()
    {
        std::cout << '\n';
        if (failed.empty())
        {
            std::cout << green() << bold() << "ALL TESTS PASSED: " << tests_run << " tests, "
                      << total_checks << " checks" << reset() << '\n';
            return;
        }

        std::cout << red() << bold() << "TESTS FAILED: " << failed.size() << " of " << tests_run << " tests, "
                  << total_failed_checks << " of " << total_checks << " checks" << reset() << '\n';
        for (const Result& result : failed)
        {
            std::cout << red() << "  " << result.name << reset() << '\n';
            printFailures(result);
        }
    }

    // Assert handler of the runner. A failed assertion inside the ECS (SWELTER_ASSERT/SWELTER_RUN_TIME_ASSERT)
    // never returns to the test, so the runner reports it here: the assertion, the test it happened in
    // and what had failed before. Then it leaves with std::_Exit(1) instead of letting Swelter call
    // std::abort(): CTest and CI get a normal failure code, there is no abort dialog on Windows, and
    // no destructor runs on a state that is known to be broken.
    void onAssertFailed(const char* expr, const char* message, std::source_location where)
    {
        std::cout << '\n' << red() << bold() << "ABORTED";
        if (current != nullptr)
        {
            std::cout << " in " << current->name;
        }
        std::cout << ": an assertion of the ECS failed" << reset() << '\n';

        std::cout << red() << "  SWELTER_ASSERT(" << expr << ")";
        if (message[0] != '\0')
        {
            std::cout << " \"" << message << "\"";
        }
        std::cout << "\n  at " << where.file_name() << ":" << where.line() << reset() << '\n';

        if (current != nullptr && !current->failures.empty())
        {
            std::cout << red() << "  Checks that had already failed in this test:" << reset() << '\n';
            printFailures(*current);
        }

        if (!failed.empty())
        {
            std::cout << red() << "  Tests that had already failed before:" << reset() << '\n';
            for (const Result& result : failed)
            {
                std::cout << red() << "  " << result.name << reset() << '\n';
                printFailures(result);
            }
        }
        std::cout.flush();
        std::_Exit(1);
    }
}

namespace SwelterTest
{
    bool registerTest(const char* suite, const char* name, TestFunction function)
    {
        registry().push_back({ suite, name, function });
        return true;
    }

    bool check(bool ok, const char* expression, std::string_view message, std::source_location location)
    {
        if (current == nullptr)
        {
            return ok;                  // Outside a test: nothing to record
        }

        ++current->checks;
        if (!ok)
        {
            current->failures.push_back({ shortPath(location.file_name()) + ":" + std::to_string(location.line()),
                                          expression, std::string{ message } });
        }
        return ok;
    }
}

int main(int argc, char** argv)
{
    colors = enableColors();
    Swelter::setAssertHandler(&onAssertFailed);

    // Some tests trigger warnings of the ECS on purpose (removing a missing component, recording a
    // command for an invalid entity...): they are expected, so they are discarded to keep the output clean.
    Swelter::setWarningHandler([](const char*, std::source_location) {});

    const std::string_view filter = argc > 1 ? argv[1] : "";

    // Suite order first; inside a suite, the order in which the tests were registered (the order
    // in the file). stable_sort keeps that second order.
    std::vector<TestCase> tests = registry();
    std::ranges::stable_sort(tests, {}, [](const TestCase& t) { return suiteRank(t.suite); });

    std::cout << bold() << "Swelter ECS tests" << reset() << '\n';

    for (const TestCase& test : tests)
    {
        Result result;
        result.name = std::string{ test.suite } + "." + test.name;
        if (!filter.empty() && result.name.find(filter) == std::string::npos)
        {
            continue;
        }

        current = &result;
        test.function();
        current = nullptr;

        ++tests_run;
        total_checks += result.checks;
        total_failed_checks += result.failures.size();

        if (result.failures.empty())
        {
            std::cout << green() << "[ PASS ] " << reset() << result.name << " (" << result.checks << " checks)\n";
        }
        else
        {
            std::cout << red() << "[ FAIL ] " << result.name << " (" << result.failures.size() << " of "
                      << result.checks << " checks failed)" << reset() << '\n';
            printFailures(result);
            failed.push_back(std::move(result));
        }
    }

    if (tests_run == 0)
    {
        std::cout << red() << bold() << "NO TESTS RUN" << reset();
        if (!filter.empty())
        {
            std::cout << red() << " (no test matches \"" << filter << "\")" << reset();
        }
        std::cout << '\n';
        return 1;
    }

    printSummary();
    return failed.empty() ? 0 : 1;
}

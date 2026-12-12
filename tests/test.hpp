#pragma once

/**
 * @file test.hpp
 * @brief Minimal unit test framework of the Swelter tests.
 *
 * - `TEST(Suite, Name) { ... }` defines a test and registers it before main() runs.
 * - `CHECK(expr)` / `CHECK(expr, "message")` records whether @p expr is true and goes on.
 * - `REQUIRE(expr)` / `REQUIRE(expr, "message")` does the same, but leaves the test if it fails.
 *
 * Tests run grouped by suite, in the order given in tests/main.cpp, and inside a suite in the
 * order they are written. All the tests of a suite must be in the same file.
 */

#include <source_location>
#include <string_view>

namespace SwelterTest
{
    using TestFunction = void (*)();

    /**
     * @brief Adds a test to the list that main() runs.
     * @return Always true: it is used to initialize a static variable.
     */
    bool registerTest(const char* suite, const char* name, TestFunction function);

    /**
     * @brief Records the result of a check in the test that is running.
     * @return @p ok, so REQUIRE can leave the test.
     */
    bool check(bool ok, const char* expression, std::string_view message = {},
               std::source_location location = std::source_location::current());
}

#define TEST(suite, name)                                                                                       \
    static void suite##_##name##_test();                                                                        \
    [[maybe_unused]] static const bool suite##_##name##_registered =                                            \
        ::SwelterTest::registerTest(#suite, #name, &suite##_##name##_test);                                     \
    static void suite##_##name##_test()

// The message is optional and must be a string literal: "" __VA_ARGS__ joins it to an empty one, so
// without a message the call gets "". It avoids ", ##__VA_ARGS__", a GNU extension (Clang warns
// about it with -Wpedantic), and __VA_OPT__, which MSVC only supports with /Zc:preprocessor.
#define CHECK(b, ...) ::SwelterTest::check(static_cast<bool>(b), #b, "" __VA_ARGS__)

#define REQUIRE(b, ...)                                                                                         \
    do                                                                                                          \
    {                                                                                                           \
        if (!CHECK(b, __VA_ARGS__)) return;                                                                     \
    } while (false)

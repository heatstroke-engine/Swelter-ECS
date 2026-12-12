#pragma once

/**
 * @file assert.hpp
 * @brief Assertions and warnings of Swelter: header-only, with their own switch and handlers the user can replace.
 *
 * Swelter doesn't use exceptions: a broken precondition is a programming error, checked with
 * an assertion in debug and not checked at all in release.
 */

#include <cstdlib>
#include <cstdio>
#include <source_location>

/**
 * @def SWELTER_DEBUG
 * @brief 1 enables the assertions, the warnings and the debug-only checks of Swelter; 0 removes them.
 *
 * By default it follows `NDEBUG`, like `assert`: on in debug builds, off in release builds.
 * Define it to force one or the other, e.g. `-DSWELTER_DEBUG=1` to keep the checks in an optimized build.
 * @warning It must have the same value in the whole program: inline functions of Swelter would
 *          otherwise be different in different translation units.
 */
#ifndef SWELTER_DEBUG
    #ifdef NDEBUG
        #define SWELTER_DEBUG 0
    #else
        #define SWELTER_DEBUG 1
    #endif
#endif

namespace Swelter
{
    /**
     * @brief Function called when an assertion fails.
     *
     * It receives the failed expression as text, the message of the assertion (empty if it had none)
     * and where it failed. After it returns, the program is stopped with `std::abort()`: a handler
     * decides how the failure is reported, not whether the program goes on.
     */
    using AssertHandler = void (*)(const char* expr, const char* message, std::source_location where);

    /**
     * @brief Function called by SWELTER_WARN.
     *
     * It receives the text of the warning and where it was written. Unlike an assertion, the
     * program goes on after it returns: a warning marks something allowed but probably wrong.
     */
    using WarningHandler = void (*)(const char* message, std::source_location where);

    /**
     * @brief Handler used when the user doesn't set one: prints the failure to `stderr`.
     * @param expr Failed expression, as text.
     * @param message Message of the assertion, or an empty string.
     * @param where Where the assertion is written.
     */
    inline void defaultAssertHandler(const char* expr, const char* message, std::source_location where)
    {
        std::fprintf(stderr, "Swelter assertion failed: %s\n", expr);
        if (message[0] != '\0')
        {
            std::fprintf(stderr, "  %s\n", message);
        }
        std::fprintf(stderr, "  at %s:%u (%s)\n",
                     where.file_name(), static_cast<unsigned>(where.line()), where.function_name());
    }

    /**
     * @brief Warning handler used when the user doesn't set one: prints the warning to `stderr`.
     * @param msg Text of the warning.
     * @param where Where the warning is written.
     */
    inline void defaultWarningHandler(const char* msg, std::source_location where)
    {
        std::fprintf(stderr, "Swelter warning: %s\n  at %s:%u (%s)\n",
                     msg, where.file_name(), static_cast<unsigned>(where.line()), where.function_name());
    }

    namespace detail
    {
        /**
         * @brief Handler called by a failed assertion.
         *
         * An inline variable: there is only one in the whole program, however many translation
         * units include this header. Changed through setAssertHandler().
         */
        inline AssertHandler assert_handler {&defaultAssertHandler};

        /**
         * @brief Handler called by SWELTER_WARN. Like assert_handler, one in the whole program.
         *        Changed through setWarningHandler().
         */
        inline WarningHandler warning_handler {&defaultWarningHandler};
    }

    /**
     * @brief Replaces the function called when an assertion fails.
     *
     * Lets an engine send the failures of Swelter to its own log or show them in its editor.
     * The program is stopped after the handler returns.
     * @code
     * Swelter::setAssertHandler([](const char* expr, const char* msg, std::source_location where) {
     *     MyEngine::log().error("ECS: {} {} at {}:{}", expr, msg, where.file_name(), where.line());
     * });
     * @endcode
     * @param h New handler, or `nullptr` to go back to defaultAssertHandler().
     * @warning Not thread-safe: set it at start-up, before any other thread uses Swelter.
     */
    inline void setAssertHandler(AssertHandler h) noexcept
    {
        detail::assert_handler = (h != nullptr) ? h : &defaultAssertHandler;
    }

    /**
     * @brief Replaces the function called by SWELTER_WARN.
     *
     * Lets an engine send the warnings of Swelter to its own log, count them, or ignore them.
     * @code
     * Swelter::setWarningHandler([](const char*, std::source_location) {});   // discard every warning
     * @endcode
     * @param h New handler, or `nullptr` to go back to defaultWarningHandler().
     * @warning Not thread-safe: set it at start-up, before any other thread uses Swelter.
     */
    inline void setWarningHandler(WarningHandler h) noexcept
    {
        detail::warning_handler = (h != nullptr) ? h : &defaultWarningHandler;
    }

    namespace detail
    {
        /**
         * @brief Called by SWELTER_ASSERT and SWELTER_RUN_TIME_ASSERT when the condition is false.
         *
         * Calls the current handler and then stops the program, whatever the handler did.
         * `std::abort()` and not `std::exit()`: a debugger stops right here with the call stack,
         * and the destructors of the static objects don't run on a state that is known to be broken.
         */
        [[noreturn]] inline void assertFailed(const char* expr, const char* message, std::source_location where)
        {
            assert_handler(expr, message, where);
            std::abort();
        }

        /**
         * @brief Called by SWELTER_WARN: passes the warning to the current warning handler and goes on.
         * @param msg Text of the warning.
         * @param where Where the warning is written.
         */
        inline void warning(const char* msg, std::source_location where)
        {
            warning_handler(msg, where);
        }
    }
}

/**
 * @def SWELTER_ASSERT(cond, ...)
 * @brief Checks @p cond in debug; if it is false, reports it to the assert handler and stops the program.
 *
 * With `SWELTER_DEBUG == 0` the condition is not evaluated, so it must not have side effects
 * (it still counts as used, so variables only used in it don't give warnings).
 * @code
 * SWELTER_ASSERT(index < size);
 * SWELTER_ASSERT(index < size, "Out of bounds index");
 * @endcode
 * @param cond Condition that must be true.
 * @param ... Optional message. It must be a string literal: it is joined to `""`, which works on
 *            every compiler without `__VA_OPT__` (MSVC only supports it with `/Zc:preprocessor`).
 */

/**
 * @def SWELTER_RUN_TIME_ASSERT(cond, ...)
 * @brief Like SWELTER_ASSERT, but @p cond is always evaluated and the macro yields its value.
 *
 * For checks whose result the code also needs in release: in debug a false condition stops the
 * program, in release it only yields `false`.
 * @code
 * if (SWELTER_RUN_TIME_ASSERT(table.isAlive(e))) { ... }    // in release, a dead entity is skipped
 * @endcode
 * @param cond Condition to check.
 * @param ... Optional message, a string literal.
 * @return `static_cast<bool>(cond)`.
 */

/**
 * @def SWELTER_WARN(message)
 * @brief In debug, reports @p message and where it was written to the warning handler, and goes on.
 *
 * For things that are allowed but probably a mistake, e.g. destroying a command buffer with pending
 * commands. By default the warning is printed to `stderr` (see setWarningHandler()).
 * @param message Text of the warning.
 */

#if SWELTER_DEBUG
    #define SWELTER_ASSERT(cond, ...)                                                   \
        do {                                                                            \
            if (!(cond)) [[unlikely]]                                                   \
                ::Swelter::detail::assertFailed(#cond, "" __VA_ARGS__,                  \
                                                std::source_location::current());       \
        } while (false)

    #define SWELTER_RUN_TIME_ASSERT(cond, ...)                                          \
        (static_cast<bool>(cond) ? true                                                 \
            : (::Swelter::detail::assertFailed(#cond, "" __VA_ARGS__,                   \
                                               std::source_location::current()), false))

    #define SWELTER_WARN(message)                                                       \
        ::Swelter::detail::warning(message, std::source_location::current())
#else
    #define SWELTER_ASSERT(cond, ...) static_cast<void>(sizeof(cond))
    #define SWELTER_RUN_TIME_ASSERT(cond, ...) static_cast<bool>(cond)
    #define SWELTER_WARN(message) static_cast<void>(sizeof(message))
#endif

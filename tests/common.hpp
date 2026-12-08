#pragma once

/**
 * @file common.hpp
 * @brief Components and helpers shared by every test file.
 */

#include "test.hpp"

#include <swelter.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <vector>

// Prints the type of the argument: a debugging aid while writing tests
void seetype(auto)
{
    std::cout << std::source_location::current().function_name() << "\n";
}

struct TPlayer {};
struct NonMove
{
    NonMove(NonMove&& other) = delete;
};
struct Position
{
    float x;
    float y;
};
struct Health
{
    float h;
};
struct Name
{
    std::string s;
};

// Counts live instances: every constructor adds one and the destructor removes one
struct Tracked
{
    inline static int alive{ 0 };
    int value{ 0 };

    explicit Tracked(int v) noexcept : value(v) { ++alive; }
    Tracked(const Tracked& other) noexcept : value(other.value) { ++alive; }
    Tracked(Tracked&& other) noexcept : value(other.value) { ++alive; }
    Tracked& operator=(const Tracked&) = default;
    Tracked& operator=(Tracked&&) = default;
    ~Tracked() { --alive; }
};

// Can be moved but not assigned (const member), and counts live instances like Tracked
struct Fixed
{
    inline static int alive{ 0 };
    const int value;

    explicit Fixed(int v) noexcept : value(v) { ++alive; }
    Fixed(const Fixed& other) noexcept : value(other.value) { ++alive; }
    Fixed(Fixed&& other) noexcept : value(other.value) { ++alive; }
    ~Fixed() { --alive; }
};

// Long enough to skip the small string optimization, so the string really owns heap memory
inline std::string longName(std::size_t i)
{
    return "entity_with_a_long_name_" + std::to_string(i);
}

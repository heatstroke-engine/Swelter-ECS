/**
 * @file test_typetraits.cpp
 * @brief Compile-time tests of the metaprogramming helpers: if this file compiles, they pass.
 */

#include "common.hpp"

// is_unique: every pair of types is compared, not only the first one with the rest
compileTimeAssertion(MP::is_unique_v<int>);
compileTimeAssertion(MP::is_unique_v<int, float, double>);
compileTimeAssertion(!MP::is_unique_v<int, int>);
compileTimeAssertion(!MP::is_unique_v<int, float, float>);
compileTimeAssertion(!MP::is_unique_v<int, float, int>);

// MP::Filter: keeps the data terms in their order, with their cv-qualifiers, and drops With/Without
[[maybe_unused]] static void filterChecks()
{
    using MP::With;
    using MP::Without;
    using MP::Typelist;
    using MP::Filter_t;
    using MP::is_same_v;

    // Empty pack
    compileTimeAssertion(is_same_v<Filter_t<>, Typelist<>>);

    // Only data terms: everything is kept, in the same order
    compileTimeAssertion(is_same_v<Filter_t<double>, Typelist<double>>);
    compileTimeAssertion(is_same_v<Filter_t<int, double>, Typelist<int, double>>);
    compileTimeAssertion(is_same_v<Filter_t<float, int, double>, Typelist<float, int, double>>);
    compileTimeAssertion(is_same_v<Filter_t<Health, Position>, Typelist<Health, Position>>);

    // Only filters: nothing is kept
    compileTimeAssertion(is_same_v<Filter_t<With<TPlayer>>, Typelist<>>);
    compileTimeAssertion(is_same_v<Filter_t<Without<TPlayer>>, Typelist<>>);
    compileTimeAssertion(is_same_v<Filter_t<With<TPlayer>, Without<Position>>, Typelist<>>);

    // Filters at the start, in the middle and at the end
    compileTimeAssertion(is_same_v<Filter_t<With<TPlayer>, Position>, Typelist<Position>>);
    compileTimeAssertion(is_same_v<Filter_t<Position, Without<TPlayer>>, Typelist<Position>>);
    compileTimeAssertion(is_same_v<Filter_t<Position, With<TPlayer>, Health>, Typelist<Position, Health>>);

    // Mixed: order and const are kept, so read and write terms can be told apart later
    compileTimeAssertion(is_same_v<
        Filter_t<Position, With<TPlayer>, const Health, Without<Name>>,
        Typelist<Position, const Health>>);

    // The wrapped type doesn't matter: a const one is dropped too
    compileTimeAssertion(is_same_v<Filter_t<With<const Health>, Position>, Typelist<Position>>);
}

// MP::base_t: removes the With/Without wrapper and the cv-qualifiers and references
[[maybe_unused]] static void baseTChecks()
{
    using MP::With;
    using MP::Without;
    using MP::base_t;
    using MP::is_same_v;

    // Plain types
    compileTimeAssertion(is_same_v<base_t<Position>, Position>);
    compileTimeAssertion(is_same_v<base_t<const Position>, Position>);
    compileTimeAssertion(is_same_v<base_t<volatile Position>, Position>);
    compileTimeAssertion(is_same_v<base_t<Position&>, Position>);
    compileTimeAssertion(is_same_v<base_t<const Position&>, Position>);
    compileTimeAssertion(is_same_v<base_t<Position&&>, Position>);

    // With / Without
    compileTimeAssertion(is_same_v<base_t<With<TPlayer>>, TPlayer>);
    compileTimeAssertion(is_same_v<base_t<Without<TPlayer>>, TPlayer>);
    compileTimeAssertion(is_same_v<base_t<With<Position>>, Position>);

    // With / Without of a cv-qualified type: the wrapped type is cleaned too
    compileTimeAssertion(is_same_v<base_t<With<const Position>>, Position>);
    compileTimeAssertion(is_same_v<base_t<Without<const Position>>, Position>);

    // So the uniqueness check catches contradictions written with different spellings
    compileTimeAssertion(!MP::is_unique_v<base_t<Position>, base_t<const Position>>);
    compileTimeAssertion(!MP::is_unique_v<base_t<Position>, base_t<Without<Position>>>);
    compileTimeAssertion(!MP::is_unique_v<base_t<Position>, base_t<With<const Position>>>);
    compileTimeAssertion(!MP::is_unique_v<base_t<With<TPlayer>>, base_t<Without<TPlayer>>>);
    compileTimeAssertion(MP::is_unique_v<base_t<Position>, base_t<const Health>, base_t<With<TPlayer>>>);
}


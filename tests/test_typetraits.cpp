/**
 * @file test_typetraits.cpp
 * @brief Compile-time tests of the metaprogramming helpers: if this file compiles, they pass.
 */

#include "common.hpp"

// is_unique: every pair of types is compared, not only the first one with the rest
static_assert(Swelter::detail::is_unique_v<int>);
static_assert(Swelter::detail::is_unique_v<int, float, double>);
static_assert(!Swelter::detail::is_unique_v<int, int>);
static_assert(!Swelter::detail::is_unique_v<int, float, float>);
static_assert(!Swelter::detail::is_unique_v<int, float, int>);

// Swelter::detail::Filter with IsFilterTerm: keeps the data terms in their order, with their cv-qualifiers, and drops With/Without
[[maybe_unused]] static void filterChecks()
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::detail::Typelist;
    using Swelter::detail::Filter_t;
    using Swelter::detail::IsFilterTerm;
    using Swelter::detail::is_same_v;

    // Empty pack
    static_assert(is_same_v<Filter_t<IsFilterTerm>, Typelist<>>);

    // Only data terms: everything is kept, in the same order
    static_assert(is_same_v<Filter_t<IsFilterTerm, double>, Typelist<double>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, int, double>, Typelist<int, double>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, float, int, double>, Typelist<float, int, double>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, Health, Position>, Typelist<Health, Position>>);

    // Only filters: nothing is kept
    static_assert(is_same_v<Filter_t<IsFilterTerm, With<TPlayer>>, Typelist<>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, Without<TPlayer>>, Typelist<>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, With<TPlayer>, Without<Position>>, Typelist<>>);

    // Filters at the start, in the middle and at the end
    static_assert(is_same_v<Filter_t<IsFilterTerm, With<TPlayer>, Position>, Typelist<Position>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, Position, Without<TPlayer>>, Typelist<Position>>);
    static_assert(is_same_v<Filter_t<IsFilterTerm, Position, With<TPlayer>, Health>, Typelist<Position, Health>>);

    // Mixed: order and const are kept, so read and write terms can be told apart later
    static_assert(is_same_v<
        Filter_t<IsFilterTerm, Position, With<TPlayer>, const Health, Without<Name>>,
        Typelist<Position, const Health>>);

    // The wrapped type doesn't matter: a const one is dropped too
    static_assert(is_same_v<Filter_t<IsFilterTerm, With<const Health>, Position>, Typelist<Position>>);
}

// Swelter::detail::Filter is generic: any one-parameter trait with a bool ::value works as the predicate
[[maybe_unused]] static void filterPredicateChecks()
{
    using Swelter::detail::Typelist;
    using Swelter::detail::Filter_t;
    using Swelter::detail::is_same_v;

    // Drops the types for which the predicate is true, and keeps the rest in order
    static_assert(is_same_v<Filter_t<std::is_const, int, const float, double>, Typelist<int, double>>);
    static_assert(is_same_v<Filter_t<std::is_const, const int, const float>, Typelist<>>);
    static_assert(is_same_v<Filter_t<std::is_const, int, double>, Typelist<int, double>>);
    static_assert(is_same_v<Filter_t<std::is_pointer, int*, Position, double*, Health>, Typelist<Position, Health>>);
}

// Swelter::detail::base_t: removes the With/Without wrapper and the cv-qualifiers and references
[[maybe_unused]] static void baseTChecks()
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::detail::base_t;
    using Swelter::detail::is_same_v;

    // Plain types
    static_assert(is_same_v<base_t<Position>, Position>);
    static_assert(is_same_v<base_t<const Position>, Position>);
    static_assert(is_same_v<base_t<volatile Position>, Position>);
    static_assert(is_same_v<base_t<Position&>, Position>);
    static_assert(is_same_v<base_t<const Position&>, Position>);
    static_assert(is_same_v<base_t<Position&&>, Position>);

    // With / Without
    static_assert(is_same_v<base_t<With<TPlayer>>, TPlayer>);
    static_assert(is_same_v<base_t<Without<TPlayer>>, TPlayer>);
    static_assert(is_same_v<base_t<With<Position>>, Position>);

    // With / Without of a cv-qualified type: the wrapped type is cleaned too
    static_assert(is_same_v<base_t<With<const Position>>, Position>);
    static_assert(is_same_v<base_t<Without<const Position>>, Position>);

    // So the uniqueness check catches contradictions written with different spellings
    static_assert(!Swelter::detail::is_unique_v<base_t<Position>, base_t<const Position>>);
    static_assert(!Swelter::detail::is_unique_v<base_t<Position>, base_t<Without<Position>>>);
    static_assert(!Swelter::detail::is_unique_v<base_t<Position>, base_t<With<const Position>>>);
    static_assert(!Swelter::detail::is_unique_v<base_t<With<TPlayer>>, base_t<Without<TPlayer>>>);
    static_assert(Swelter::detail::is_unique_v<base_t<Position>, base_t<const Health>, base_t<With<TPlayer>>>);
}


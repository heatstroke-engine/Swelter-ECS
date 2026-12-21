/**
 * @file test_registry.cpp
 * @brief Tests of the component and bundle registries with several threads (#43).
 */

#include "common.hpp"

#include <bitset>
#include <latch>
#include <thread>
#include <utility>

namespace
{
    // One different component type for each N, with a different size, so the test can check
    // that each ID points to the information of its own type. They are used only in this file:
    // they are registered here for the first time.
    template<std::size_t N>
    struct RegCmp
    {
        std::uint32_t data[N + 1];
    };

    constexpr std::size_t REG_TYPES   = 64;
    constexpr std::size_t REG_THREADS = 4;

    using RegisterFn = Swelter::CmpId_t (*)();

    // CmpRegistry::id of each RegCmp<N>, indexed by N: lets each thread register them in its own order
    template<std::size_t... Ns>
    constexpr std::array<RegisterFn, sizeof...(Ns)> registerFunctions(std::index_sequence<Ns...>)
    {
        return { &Swelter::CmpRegistry::id<RegCmp<Ns>>... };
    }

    template<std::size_t... Ns>
    constexpr std::array<std::uint32_t, sizeof...(Ns)> typeSizes(std::index_sequence<Ns...>)
    {
        return { static_cast<std::uint32_t>(sizeof(RegCmp<Ns>))... };
    }

    // Components of the bundle test, new too: BundleCmp<0..7> go first in a bundle and
    // BundleCmp<8..15> second, so the 64 bundles below are all different sets.
    template<std::size_t N>
    struct BundleCmp
    {
        std::uint32_t data[N + 1];
    };

    constexpr std::size_t BUNDLE_TYPES = 64;

    // Bundle N has two components: A = BundleCmp<N / 8> and B = BundleCmp<8 + N % 8>.
    // Even bundles are written <A, B> and odd ones <B, A>, so the declared order isn't always the sorted one.
    template<std::size_t N>
    Swelter::BundleId_t registerBundle()
    {
        using A = BundleCmp<N / 8>;
        using B = BundleCmp<8 + N % 8>;

        if constexpr (N % 2 == 0)
        {
            return Swelter::BundleRegistry::id<A, B>();
        }
        else
        {
            return Swelter::BundleRegistry::id<B, A>();
        }
    }

    // Component IDs of bundle N in the order its types are written (to check declaredIds())
    template<std::size_t N>
    std::vector<Swelter::CmpId_t> declaredOf()
    {
        const Swelter::CmpId_t a = Swelter::CmpRegistry::id<BundleCmp<N / 8>>();
        const Swelter::CmpId_t b = Swelter::CmpRegistry::id<BundleCmp<8 + N % 8>>();

        return N % 2 == 0 ? std::vector<Swelter::CmpId_t>{ a, b } : std::vector<Swelter::CmpId_t>{ b, a };
    }

    using BundleFn = Swelter::BundleId_t (*)();
    using DeclaredFn = std::vector<Swelter::CmpId_t> (*)();

    template<std::size_t... Ns>
    constexpr std::array<BundleFn, sizeof...(Ns)> bundleFunctions(std::index_sequence<Ns...>)
    {
        return { &registerBundle<Ns>... };
    }

    template<std::size_t... Ns>
    constexpr std::array<DeclaredFn, sizeof...(Ns)> declaredFunctions(std::index_sequence<Ns...>)
    {
        return { &declaredOf<Ns>... };
    }
}

// Several threads register the same 64 new types at the same time, each one starting at a
// different type. So two threads often register the same type at once (the function-local
// static) and two different types at once (the atomic counter). With ThreadSanitizer this test
// fails if the registry goes back to a table that grows (emplace_back) or to a plain counter.
TEST(Registry, CmpRegistryManyThreads)
{
    constexpr auto functions = registerFunctions(std::make_index_sequence<REG_TYPES>{});
    constexpr auto sizes = typeSizes(std::make_index_sequence<REG_TYPES>{});

    const std::size_t registered_before = Swelter::CmpRegistry::count();
    REQUIRE(registered_before + REG_TYPES <= Swelter::MAX_COMPONENTS, "Not enough free IDs for the test");

    std::array<std::array<Swelter::CmpId_t, REG_TYPES>, REG_THREADS> ids{};
    std::latch start{ REG_THREADS };

    auto registerAll = [&](std::size_t t)
    {
        start.arrive_and_wait(); // All the threads start registering at the same time

        for (std::size_t k{}; k < REG_TYPES; ++k)
        {
            const std::size_t n = (k + t * (REG_TYPES / REG_THREADS)) % REG_TYPES;
            ids[t][n] = functions[n]();
        }
    };

    std::array<std::thread, REG_THREADS> threads;
    for (std::size_t t{}; t < REG_THREADS; ++t)
    {
        threads[t] = std::thread(registerAll, t);
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    // Each type was registered once: the count went up by exactly the number of types
    CHECK(Swelter::CmpRegistry::count() == registered_before + REG_TYPES);

    std::bitset<Swelter::MAX_COMPONENTS> seen;
    for (std::size_t n{}; n < REG_TYPES; ++n)
    {
        const Swelter::CmpId_t id = ids[0][n];

        // Every thread got the same ID for the same type
        for (std::size_t t{ 1 }; t < REG_THREADS; ++t)
        {
            CHECK(ids[t][n] == id);
        }

        // The ID is new and no other type got it
        CHECK(id >= registered_before && id < registered_before + REG_TYPES);
        CHECK(!seen.test(id), "Two types got the same ID");
        seen.set(id);

        // The slot of the ID holds the information of this type, not of another one
        const Swelter::ComponentInfo info = Swelter::CmpRegistry::info(id);
        CHECK(info.valid);
        CHECK(info.size == sizes[n]);
        CHECK(info.align == alignof(std::uint32_t));

        // Asking again from this thread gives the same ID
        CHECK(functions[n]() == id);
    }
}

// Same idea with bundles: several threads register the same 64 new bundles at the same time,
// each one starting at a different bundle. Registering a bundle also registers its components
// for the first time, so this checks both registries working together.
TEST(Registry, BundleRegistryManyThreads)
{
    constexpr auto functions = bundleFunctions(std::make_index_sequence<BUNDLE_TYPES>{});
    constexpr auto declared = declaredFunctions(std::make_index_sequence<BUNDLE_TYPES>{});

    std::array<std::array<Swelter::BundleId_t, BUNDLE_TYPES>, REG_THREADS> ids{};
    std::latch start{ REG_THREADS };

    auto registerAll = [&](std::size_t t)
    {
        start.arrive_and_wait(); // All the threads start registering at the same time

        for (std::size_t k{}; k < BUNDLE_TYPES; ++k)
        {
            const std::size_t n = (k + t * (BUNDLE_TYPES / REG_THREADS)) % BUNDLE_TYPES;
            ids[t][n] = functions[n]();
        }
    };

    std::array<std::thread, REG_THREADS> threads;
    for (std::size_t t{}; t < REG_THREADS; ++t)
    {
        threads[t] = std::thread(registerAll, t);
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    std::bitset<Swelter::MAX_BUNDLES> seen;
    for (std::size_t n{}; n < BUNDLE_TYPES; ++n)
    {
        const Swelter::BundleId_t id = ids[0][n];

        // Every thread got the same ID for the same bundle
        for (std::size_t t{ 1 }; t < REG_THREADS; ++t)
        {
            CHECK(ids[t][n] == id);
        }

        // No other bundle got this ID
        REQUIRE(id < Swelter::MAX_BUNDLES);
        CHECK(!seen.test(id), "Two bundles got the same ID");
        seen.set(id);

        // The slot of the ID holds the components of this bundle, not of another one
        const std::vector<Swelter::CmpId_t> expected_declared = declared[n]();
        std::vector<Swelter::CmpId_t> expected_sorted = expected_declared;
        std::ranges::sort(expected_sorted);

        CHECK(Swelter::BundleRegistry::declaredIds(id) == expected_declared);
        CHECK(Swelter::BundleRegistry::ids(id) == expected_sorted);

        // Asking again from this thread gives the same ID
        CHECK(functions[n]() == id);
    }
}

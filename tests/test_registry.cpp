/**
 * @file test_registry.cpp
 * @brief Tests of the registries with several threads (#43).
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

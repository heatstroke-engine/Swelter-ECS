/**
 * @file test_singleton.cpp
 * @brief Tests of the singletons: SingletonRegistry, SingletonArena, the World storage and the
 *        Singleton<T> terms of the Schedule.
 */

#include "common.hpp"

#include <atomic>
#include <thread>
#include <utility>

namespace
{
    struct STime  { float dt{ 0.f }; float total{ 0.f }; };
    struct SInput { bool right{ false }; };
    struct SScore { int points{ 0 }; };
    struct SConfig
    {
        int width;
        int height;
        std::vector<int> cells;
        SConfig(int w, int h) : width(w), height(h), cells(static_cast<std::size_t>(w * h), 0) {}
    };

    struct STiny  { char c[3]{}; };                                         // Leaves the offset odd
    struct SAligned8 { double d{ 0.0 }; };                                  // Needs an address multiple of 8
#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable: 4324)      // Padded because of alignas: that is the point of this type
#endif
    struct alignas(128) SWide { int x{ 0 }; };                              // More aligned than a block
#ifdef _MSC_VER
    #pragma warning(pop)
#endif
    struct SHuge { std::byte data[Swelter::detail::BLOCK_SIZE + 1]; };      // Bigger than a block

    // Records the order in which the instances are destroyed
    struct SRecorder
    {
        inline static std::vector<int> destroyed{};
        int id;
        explicit SRecorder(int i) : id(i) {}
        ~SRecorder() { destroyed.push_back(id); }
    };

    template<typename T>
    bool alignedTo(const T* p, std::size_t a)
    {
        return reinterpret_cast<std::uintptr_t>(p) % a == 0;
    }
}

// Compile time: the helpers that split the terms of a system
[[maybe_unused]] static void singletonTraitsChecks()
{
    using Swelter::Singleton;
    using Swelter::detail::Typelist;
    using Swelter::detail::Filter_t;
    using Swelter::detail::is_same_v;

    // SingletonInner keeps the const of the wrapped type, Base would remove it
    static_assert(is_same_v<Swelter::detail::SingletonInner_t<Singleton<const STime>>, const STime>);
    static_assert(is_same_v<Swelter::detail::SingletonInner_t<Singleton<STime>>, STime>);

    static_assert(Swelter::detail::isSingleton_v<Singleton<STime>>);
    static_assert(!Swelter::detail::isSingleton_v<STime>);
    static_assert(!Swelter::detail::isSingleton_v<Swelter::With<STime>>);

    // The two filters split the terms: query terms on one side, singletons on the other, in order
    static_assert(is_same_v<
        Filter_t<Swelter::detail::IsSingletonTerm, Position, Singleton<const STime>, Swelter::With<TPlayer>, Singleton<SScore>>,
        Typelist<Position, Swelter::With<TPlayer>>>);
    static_assert(is_same_v<
        Filter_t<Swelter::detail::IsNotSingletonTerm, Position, Singleton<const STime>, Swelter::With<TPlayer>, Singleton<SScore>>,
        Typelist<Singleton<const STime>, Singleton<SScore>>>);

    // A system with only singletons gets an empty query
    using Node = Swelter::detail::SystemNode<void (*)(Swelter::Query<>&, Swelter::CommandBuffer&, const Swelter::World&, STime&), Singleton<STime>>;
    static_assert(is_same_v<Node::QueryType, Swelter::Query<>>);
}

// Registry: dense IDs, shared by every spelling of the same type, separate from the components
TEST(Singleton, Registry)
{
    using Swelter::SingletonRegistry;

    const auto time = SingletonRegistry::id<STime>();
    const auto input = SingletonRegistry::id<SInput>();

    CHECK(time != input);
    CHECK(SingletonRegistry::id<STime>() == time, "the ID is assigned only once");

    // cv-qualifiers and references don't create a new type
    CHECK(SingletonRegistry::id<const STime>() == time);
    CHECK(SingletonRegistry::id<STime&>() == time);
    CHECK(SingletonRegistry::id<const STime&>() == time);

    // Dense: every ID is below the number of registered types
    CHECK(time < SingletonRegistry::count());
    CHECK(input < SingletonRegistry::count());
    CHECK(SingletonRegistry::count() <= Swelter::MAX_SINGLETONS);

    // Registering a singleton doesn't register a component
    const std::size_t components = Swelter::CmpRegistry::count();
    SingletonRegistry::id<SScore>();
    CHECK(Swelter::CmpRegistry::count() == components);
}

// Arena: alignment, big singletons, stable addresses and destruction
TEST(Singleton, Arena)
{
    using Swelter::SingletonArena;

    // Each object is aligned to its own alignment, also after a smaller one
    {
        SingletonArena a;
        STiny* tiny = a.allocate<STiny>();
        SAligned8* d = a.allocate<SAligned8>(SAligned8{ 2.5 });
        SWide* wide = a.allocate<SWide>();

        CHECK(alignedTo(tiny, alignof(STiny)));
        CHECK(alignedTo(d, alignof(SAligned8)), "the offset is aligned, not the size");
        CHECK(alignedTo(wide, 128), "more aligned than a block: own allocation");
        CHECK(d->d == 2.5);
    }

    // Bigger than a block: own allocation, still usable
    {
        SingletonArena a;
        STime* before = a.allocate<STime>(STime{ 1.f, 0.f });
        SHuge* huge = a.allocate<SHuge>();
        huge->data[0] = std::byte{ 7 };
        huge->data[Swelter::detail::BLOCK_SIZE] = std::byte{ 9 };
        STime* after = a.allocate<STime>(STime{ 2.f, 0.f });

        CHECK(huge->data[0] == std::byte{ 7 } && huge->data[Swelter::detail::BLOCK_SIZE] == std::byte{ 9 });
        CHECK(before->dt == 1.f && after->dt == 2.f);
    }

    // Addresses never change: fill several blocks and check the first object
    {
        SingletonArena a;
        SScore* first = a.allocate<SScore>(SScore{ 42 });
        std::vector<SScore*> all{ first };
        const std::size_t n = 3 * Swelter::detail::BLOCK_SIZE / sizeof(SScore);
        for (std::size_t i{ 1 }; i < n; ++i)
        {
            all.push_back(a.allocate<SScore>(SScore{ static_cast<int>(i) }));
        }

        CHECK(first->points == 42);
        bool intact = true;
        for (std::size_t i{ 1 }; i < n; ++i)
        {
            intact = intact && all[i]->points == static_cast<int>(i);
        }
        CHECK(intact, "every object keeps its value after new blocks are added");
    }

    // Constructor arguments are forwarded
    {
        SingletonArena a;
        SConfig* cfg = a.allocate<SConfig>(4, 3);
        CHECK(cfg->width == 4 && cfg->height == 3 && cfg->cells.size() == 12);
    }

    // Destructors run once each, newest first
    {
        SRecorder::destroyed.clear();
        {
            SingletonArena a;
            a.allocate<SRecorder>(1);
            a.allocate<SRecorder>(2);
            a.allocate<SRecorder>(3);
        }
        CHECK((SRecorder::destroyed == std::vector<int>{ 3, 2, 1 }));
    }

    // Also the big ones, and objects that own memory
    {
        const int alive = Tracked::alive;
        {
            SingletonArena a;
            a.allocate<Tracked>(1);
            a.allocate<SHuge>();
            a.allocate<Tracked>(2);
            CHECK(Tracked::alive == alive + 2);
        }
        CHECK(Tracked::alive == alive);
    }

    // Moving the arena keeps the addresses and destroys each object only once
    {
        const int alive = Tracked::alive;
        {
            SingletonArena a;
            Tracked* t = a.allocate<Tracked>(5);
            SingletonArena b(std::move(a));
            CHECK(t->value == 5);
            CHECK(Tracked::alive == alive + 1);

            // The moved-from arena can still be used
            a.allocate<Tracked>(6);
            CHECK(Tracked::alive == alive + 2);
        }
        CHECK(Tracked::alive == alive);
    }
}

// World: emplaceSingleton and getSingleton
TEST(Singleton, World)
{
    using Swelter::World;

    // Create with arguments, read back the same object
    {
        World w;
        STime& t = w.emplaceSingleton<STime>(STime{ 0.5f, 0.f });
        SConfig& cfg = w.emplaceSingleton<SConfig>(8, 2);

        CHECK(&w.getSingleton<STime>() == &t);
        CHECK(w.getSingleton<STime>().dt == 0.5f);
        CHECK(w.getSingleton<SConfig>().cells.size() == 16);

        // Writes through getSingleton are seen by everyone
        w.getSingleton<STime>().total = 3.f;
        CHECK(t.total == 3.f);

        // const T gives a read-only reference to the same object
        const STime& ct = w.getSingleton<const STime>();
        CHECK(&ct == &t);

        // A const World only gives read access
        const World& cw = w;
        CHECK(&cw.getSingleton<STime>() == &t);
        static_assert(std::is_same_v<decltype(cw.getSingleton<STime>()), const STime&>);

        CHECK(&cfg == &w.getSingleton<SConfig>());
    }

    // References stay valid when more singletons are created
    {
        World w;
        STime& t = w.emplaceSingleton<STime>();
        w.emplaceSingleton<SInput>();
        w.emplaceSingleton<SScore>();
        w.emplaceSingleton<SConfig>(64, 64);
        CHECK(&w.getSingleton<STime>() == &t);
    }

    // Each world has its own singletons, and may not have all the registered types
    {
        World a;
        World b;
        a.emplaceSingleton<SScore>(SScore{ 1 });
        b.emplaceSingleton<SInput>();                   // b has a type that a doesn't
        b.emplaceSingleton<SScore>(SScore{ 2 });

        CHECK(a.getSingleton<SScore>().points == 1);
        CHECK(b.getSingleton<SScore>().points == 2);
        CHECK(&a.getSingleton<SScore>() != &b.getSingleton<SScore>());
    }

    // Singletons die with their world
    {
        const int alive = Tracked::alive;
        {
            World w;
            w.emplaceSingleton<Tracked>(7);
            CHECK(Tracked::alive == alive + 1);
            CHECK(w.getSingleton<Tracked>().value == 7);
        }
        CHECK(Tracked::alive == alive);
    }

    // Singletons don't create archetypes or entities
    {
        World w;
        const std::size_t archetypes = w.debugArchetypeCount();
        w.emplaceSingleton<STime>();
        CHECK(w.debugArchetypeCount() == archetypes);
    }
}

// Schedule: Singleton<T> terms are passed to the system after the three fixed parameters
TEST(Singleton, Schedule)
{
    using Swelter::World;
    using Swelter::Schedule;
    using Swelter::CommandBuffer;
    using Swelter::SingletonRegistry;
    using Swelter::detail::SystemBase;
    using Swelter::detail::SystemNode;
    using Swelter::Singleton;

    // Access modes: Singleton<const T> is a read, Singleton<T> a write, apart from the components
    {
        World w;
        auto sys = [](auto&, CommandBuffer&, const World&, const STime&, SScore&) {};
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health, Singleton<const STime>, Position, Singleton<SScore>>>(w, "collect", std::move(sys));

        CHECK(node->read.count() == 1 && node->read.test(Swelter::CmpRegistry::id<Health>()));
        CHECK(node->write.count() == 1 && node->write.test(Swelter::CmpRegistry::id<Position>()));
        CHECK(node->singleton_read.count() == 1 && node->singleton_read.test(SingletonRegistry::id<STime>()));
        CHECK(node->singleton_write.count() == 1 && node->singleton_write.test(SingletonRegistry::id<SScore>()));
    }

    // A system that only writes a singleton, and one that reads it and iterates the entities
    {
        World w;
        w.emplaceSingleton<STime>();
        w.emplaceSingleton<SInput>(SInput{ true });
        for (int i{}; i < 4; ++i)
        {
            w.create(Position{ 0.f, 0.f });
        }

        Schedule s(w);
        int time_calls{ 0 };
        s.add<Singleton<STime>>("time",
            [&time_calls](auto& q, CommandBuffer&, const World&, STime& t) {
                static_assert(std::is_same_v<std::remove_cvref_t<decltype(q)>, Swelter::Query<>>);
                ++time_calls;
                t.dt = 0.5f;
                t.total += t.dt;
            });
        s.add<Position, Singleton<const STime>, Singleton<const SInput>>("move",
            [](auto& q, CommandBuffer&, const World&, const STime& t, const SInput& in) {
                q.each([&](Position& p) {
                    if (in.right) p.x += t.dt;
                });
            });

        s.run();
        s.run();

        CHECK(time_calls == 2);
        CHECK(w.getSingleton<STime>().total == 1.f, "the write of 'time' is kept between frames");

        bool moved = true;
        std::size_t count{ 0 };
        w.query<const Position>().each([&](const Position& p) {
            ++count;
            moved = moved && p.x == 1.f;
        });
        CHECK(count == 4 && moved, "'move' sees the value written by 'time' in the same frame");
    }

    // The singleton is looked up on every run: it can be created after the system is added
    {
        World w;
        Schedule s(w);
        int seen{ -1 };
        s.add<Singleton<const SScore>>("read",
            [&seen](auto&, CommandBuffer&, const World&, const SScore& score) { seen = score.points; });

        w.emplaceSingleton<SScore>(SScore{ 9 });
        s.run();
        CHECK(seen == 9);

        w.getSingleton<SScore>().points = 10;
        s.run();
        CHECK(seen == 10);
    }

    // The order of the parameters is the order of the Singleton terms, wherever they are written
    {
        World w;
        w.emplaceSingleton<SScore>(SScore{ 3 });
        w.emplaceSingleton<STime>(STime{ 0.25f, 0.f });
        Schedule s(w);
        float got_dt{ 0.f };
        int got_points{ 0 };
        s.add<Singleton<const STime>, Position, Singleton<const SScore>>("order",
            [&](auto&, CommandBuffer&, const World&, const STime& t, const SScore& sc) {
                got_dt = t.dt;
                got_points = sc.points;
            });
        s.run();
        CHECK(got_dt == 0.25f && got_points == 3);
    }

    // A system without singletons keeps the old signature
    {
        World w;
        w.create(Position{ 1.f, 0.f });
        Schedule s(w);
        int visited{ 0 };
        s.add<const Position>("plain",
            [&visited](auto& q, CommandBuffer&, const World&) { q.each([&](const Position&) { ++visited; }); });
        s.run();
        CHECK(visited == 1);
    }

    // An empty query never collects archetypes, even when new ones appear
    {
        World w;
        w.create(Position{}, Health{});
        Swelter::Query<> q(w);
        CHECK(q.debugMatchedCount() == 0);
        w.create(Position{}, Health{}, TPlayer{});
        q.debugUpdate();
        CHECK(q.debugMatchedCount() == 0);
    }
}

namespace
{
    // Singleton types created only by the next test, so they are new to every World
    template<int N>
    struct SLate { int value{ N }; };

    constexpr int LATE_SINGLETONS = 16;
    constexpr std::size_t SINGLETON_READERS = 4;

    template<int... Ns>
    void emplaceLate(Swelter::World& w, std::integer_sequence<int, Ns...>)
    {
        (w.emplaceSingleton<SLate<Ns>>(), ...);
    }

    template<int... Ns>
    bool checkLate(const Swelter::World& w, std::integer_sequence<int, Ns...>)
    {
        return ((w.getSingleton<SLate<Ns>>().value == Ns) && ...);
    }
}

// Creating singletons while other threads read another one (#43). The table of the World has a
// fixed size, so the new ones never move it: with a table that grows (std::vector + resize),
// ThreadSanitizer reports a data race between the resize and the readers.
TEST(Singleton, CreateWhileReading)
{
    Swelter::World w;
    w.emplaceSingleton<STime>(STime{ 1.f, 2.f });

    std::atomic<bool> stop{ false };
    std::atomic<std::size_t> reading{ 0 };     // Readers that have already read the singleton once
    std::array<std::size_t, SINGLETON_READERS> wrong{};
    std::array<std::size_t, SINGLETON_READERS> reads{};

    auto reader = [&](std::size_t t)
    {
        const Swelter::World& cw = w;

        do
        {
            const STime& time = cw.getSingleton<STime>();
            if (time.dt != 1.f || time.total != 2.f)
            {
                ++wrong[t];
            }
            if (++reads[t] == 1)
            {
                ++reading;
            }
        } while (!stop.load(std::memory_order_relaxed));
    };

    std::array<std::thread, SINGLETON_READERS> threads;
    for (std::size_t t{}; t < SINGLETON_READERS; ++t)
    {
        threads[t] = std::thread(reader, t);
    }

    // Every reader is already reading before the main thread creates more singletons
    while (reading.load() < SINGLETON_READERS)
    {
        std::this_thread::yield();
    }
    emplaceLate(w, std::make_integer_sequence<int, LATE_SINGLETONS>{});
    stop = true;

    for (auto& thread : threads)
    {
        thread.join();
    }

    for (std::size_t t{}; t < SINGLETON_READERS; ++t)
    {
        CHECK(wrong[t] == 0, "A reader saw a wrong value of the singleton");
        CHECK(reads[t] > 0);
    }
    CHECK(checkLate(w, std::make_integer_sequence<int, LATE_SINGLETONS>{}), "A new singleton lost its value");
}

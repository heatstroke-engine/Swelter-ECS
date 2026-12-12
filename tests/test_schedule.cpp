/**
 * @file test_schedule.cpp
 * @brief Tests of the systems: SystemNode and Schedule.
 */

#include "common.hpp"

// System node: a system of any type, used through a pointer to the base as the Schedule will do
TEST(Schedule, SystemNode)
{
    using Swelter::Entity;
    using Swelter::World;
    using Swelter::CommandBuffer;
    using Swelter::detail::SystemBase;
    using Swelter::detail::SystemNode;

    // Name and access modes, read through the base
    {
        World w;
        auto sys = [](auto&, CommandBuffer&, const World&) {};
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health, Position, Swelter::With<TPlayer>, Swelter::Without<Name>>>(w, "movement", std::move(sys));

        CHECK(node->name == "movement");
        CHECK(node->read.count() == 1 && node->read.test(Swelter::CmpRegistry::id<Health>()));
        CHECK(node->write.count() == 1 && node->write.test(Swelter::CmpRegistry::id<Position>()));
    }

    // run() calls the system with its query, its buffer and the world; the values are written at once
    {
        World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ 1.f });
        }
        w.create(Position{ 100.f, 0.f });           // doesn't match: no Health

        std::size_t visited{ 0 };
        auto sys = [&visited](auto& q, CommandBuffer&, const World&) {
            q.each([&](const Health& h, Position& p) {
                ++visited;
                p.y += h.h;
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health, Position>>(w, "move", std::move(sys));

        node->run(w);
        CHECK(visited == 10);
        node->run(w);
        CHECK(visited == 20);

        std::size_t moved{ 0 };
        w.query<const Position>().each([&](const Position& p) {
            if (p.y == 2.f) ++moved;
        });
        CHECK(moved == 10);
    }

    // Structural changes wait in the buffer until apply()
    {
        World w;
        const Entity target = w.create(Position{}, Health{ 0.f });
        const Entity other = w.create(Position{}, Health{ 5.f });

        auto sys = [](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](Entity e, const Health& h) {
                if (h.h <= 0.f) cmd.destroy(e);
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health>>(w, "death", std::move(sys));

        node->run(w);
        CHECK(w.valid(target) && w.valid(other));      // still there: nothing applied yet

        node->apply();
        CHECK(!w.valid(target) && w.valid(other));

        node->apply();                                           // empty buffer: does nothing
        CHECK(w.valid(other));
    }

    // The const World& reads other entities
    {
        World w;
        const Entity leader = w.create(Position{ 7.f, 8.f });
        const Entity follower = w.create(Health{ 0.f });

        auto sys = [leader](auto& q, CommandBuffer&, const World& world) {
            q.each([&](Health& h) {
                h.h = world.get<Position>(leader).x;
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, Health>>(w, "follow", std::move(sys));

        node->run(w);
        CHECK(w.get<Health>(follower).h == 7.f);
    }

    // The query is cached but sees archetypes created after the node
    {
        World w;
        w.create(Health{ 1.f });

        std::size_t visited{ 0 };
        auto sys = [&visited](auto& q, CommandBuffer&, const World&) {
            q.each([&](const Health&) { ++visited; });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health>>(w, "count", std::move(sys));

        node->run(w);
        CHECK(visited == 1);

        w.create(Health{ 1.f }, Position{});        // new archetype
        w.create(Health{ 1.f }, TPlayer{});         // another one
        visited = 0;
        node->run(w);
        CHECK(visited == 3);
    }

    // The callable is stored by value: a mutable lambda keeps its state between runs
    {
        World w;
        int last{ 0 };
        auto sys = [n = 0, &last](auto&, CommandBuffer&, const World&) mutable {
            last = ++n;
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health>>(w, "mutable", std::move(sys));

        node->run(w);
        node->run(w);
        node->run(w);
        CHECK(last == 3);
    }

    // An lvalue callable (F is a reference type): the node keeps its own copy
    {
        World w;
        struct Counter
        {
            int runs{ 0 };
            int* out{ nullptr };
            void operator()(Swelter::Query<const Health>&, CommandBuffer&, const World&) { *out = ++runs; }
        };

        int out{ 0 };
        Counter counter{ 0, &out };
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<Counter&, const Health>>(w, "counter", counter);

        node->run(w);
        node->run(w);
        CHECK(out == 2);
        CHECK(counter.runs == 0);           // the original is untouched: the node runs a copy
    }

    // Destroying the node through the base runs the derived destructor: pending commands are discarded
    {
        const int alive_before = Tracked::alive;
        World w;
        w.create(Health{ 1.f });
        Entity spawned = Swelter::NULL_ENTITY;

        auto sys = [&spawned](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](const Health&) {
                spawned = cmd.create(Position{}, Tracked{ 1 });
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health>>(w, "spawner", std::move(sys));

        node->run(w);
        CHECK(w.valid(spawned) && !w.isLive(spawned));
        CHECK(Tracked::alive == alive_before + 1);

        node.reset();                                 // never applied (this prints a warning)
        CHECK(!w.valid(spawned));
        CHECK(Tracked::alive == alive_before);
    }
}

// A system written as a struct: its state is a normal member
struct CountHealth
{
    int* out{ nullptr };
    int runs{ 0 };
    void operator()(Swelter::Query<const Health>& q, Swelter::CommandBuffer&, const Swelter::World&)
    {
        ++runs;
        q.each([&](const Health&) { ++*out; });
    }
};

// Schedule::add: every kind of callable is registered in order, with its name and its access modes
TEST(Schedule, Add)
{
    using Swelter::World;
    using Swelter::CommandBuffer;

    // A new schedule has no systems
    {
        World w;
        Swelter::Schedule s(w);
        CHECK(s.debugSystemCount() == 0);
    }

    // rvalue lambda, lvalue lambda, struct and mutable lambda: in registration order
    {
        World w;
        Swelter::Schedule s(w);

        s.add<const Health, Position>("move", [](auto&, CommandBuffer&, const World&) {});

        auto follow = [](auto&, CommandBuffer&, const World&) {};
        s.add<Health, Swelter::With<TPlayer>>("follow", follow);                  // lvalue: the schedule keeps a copy

        int out{ 0 };
        s.add<const Health>("count", CountHealth{ &out });

        // A mutable lambda changes its own state. n is only written, so it is read once to keep
        // Clang from warning that it is set but not used.
        s.add<const Position, Swelter::Without<Name>>("mutable", [n = 0](auto&, CommandBuffer&, const World&) mutable { ++n; static_cast<void>(n); });

        CHECK(s.debugSystemCount() == 4);
        CHECK(s.debugSystem(0).name == "move");
        CHECK(s.debugSystem(1).name == "follow");
        CHECK(s.debugSystem(2).name == "count");
        CHECK(s.debugSystem(3).name == "mutable");

        const Swelter::CmpId_t health = Swelter::CmpRegistry::id<Health>();
        const Swelter::CmpId_t position = Swelter::CmpRegistry::id<Position>();

        // move: reads Health, writes Position
        CHECK(s.debugSystem(0).read.count() == 1 && s.debugSystem(0).read.test(health));
        CHECK(s.debugSystem(0).write.count() == 1 && s.debugSystem(0).write.test(position));

        // follow: writes Health; the With filter is not an access
        CHECK(s.debugSystem(1).read.none());
        CHECK(s.debugSystem(1).write.count() == 1 && s.debugSystem(1).write.test(health));

        // count: reads Health
        CHECK(s.debugSystem(2).read.count() == 1 && s.debugSystem(2).read.test(health));
        CHECK(s.debugSystem(2).write.none());

        // mutable: reads Position; the Without filter is not an access
        CHECK(s.debugSystem(3).read.count() == 1 && s.debugSystem(3).read.test(position));
        CHECK(s.debugSystem(3).write.none());
    }

    // Two schedules over the same world are independent
    {
        World w;
        Swelter::Schedule a(w);
        Swelter::Schedule b(w);

        a.add<const Health>("a1", [](auto&, CommandBuffer&, const World&) {});
        a.add<const Health>("a2", [](auto&, CommandBuffer&, const World&) {});
        b.add<const Health>("a1", [](auto&, CommandBuffer&, const World&) {});   // same name, other schedule: allowed

        CHECK(a.debugSystemCount() == 2 && b.debugSystemCount() == 1);
    }

    // Moving a schedule takes its systems
    {
        World w;
        Swelter::Schedule a(w);
        a.add<const Health>("only", [](auto&, CommandBuffer&, const World&) {});

        Swelter::Schedule b(std::move(a));
        CHECK(b.debugSystemCount() == 1 && b.debugSystem(0).name == "only");
    }
}

// Schedule::add: systems that must not compile. Uncomment one at a time to see the message.
[[maybe_unused]] static void scheduleSignatureCompileErrors()
{
    Swelter::World w;
    Swelter::Schedule s(w);
    using Swelter::World;
    using Swelter::CommandBuffer;

    // Without the buffer
    // s.add<const Health>("no_cmd", [](auto&, const World&) {});

    // Parameters in another order
    // s.add<const Health>("order", [](CommandBuffer&, auto&, const World&) {});

    // Write access to the world: structural changes only through the buffer
    // s.add<const Health>("world", [](auto&, CommandBuffer&, World&) {});

    // A query with other terms
    // s.add<const Health>("terms", [](Swelter::Query<Health>&, CommandBuffer&, const World&) {});

    // Buffer by value: it can't be copied
    // s.add<const Health>("copy", [](auto&, CommandBuffer, const World&) {});

    // Not a callable
    // s.add<const Health>("int", 5);

    // Adding a system from inside a running system: compiles, but fails at run time (debug)
    // s.add<const Health>("adder", [&s](auto&, CommandBuffer&, const World&) {
    //     s.add<const Health>("added", [](auto&, CommandBuffer&, const World&) {});
    // });
    // w.create(Health{ 1.f });
    // s.run();

    // Running the schedule from inside one of its systems: compiles, but fails at run time (debug)
    // s.add<const Health>("recursive", [&s](auto&, CommandBuffer&, const World&) { s.run(); });
    // s.run();

    // Repeated name: compiles, but fails at run time (debug)
    // s.add<const Health>("twice", [](auto&, CommandBuffer&, const World&) {});
    // s.add<const Health>("twice", [](auto&, CommandBuffer&, const World&) {});
}

// Schedule::run: systems in registration order, each buffer applied when its system ends
TEST(Schedule, Run)
{
    using Swelter::Entity;
    using Swelter::World;
    using Swelter::CommandBuffer;

    // An empty schedule does nothing
    {
        World w;
        const Entity e = w.create(Position{ 1.f, 1.f });
        Swelter::Schedule s(w);
        s.run();
        CHECK(w.isLive(e) && w.get<Position>(e).x == 1.f);
    }

    // Registration order, frame after frame
    {
        World w;
        Swelter::Schedule s(w);
        std::vector<std::string> trace;

        s.add<const Health>("a", [&trace](auto&, CommandBuffer&, const World&) { trace.push_back("a"); });
        s.add<const Health>("b", [&trace](auto&, CommandBuffer&, const World&) { trace.push_back("b"); });
        s.add<const Health>("c", [&trace](auto&, CommandBuffer&, const World&) { trace.push_back("c"); });

        s.run();
        s.run();
        CHECK((trace == std::vector<std::string>{ "a", "b", "c", "a", "b", "c" }));
    }

    // Values are written at once: the next system sees them in the same frame
    {
        World w;
        const Entity e = w.create(Position{ 0.f, 0.f }, Health{ 2.f });
        Swelter::Schedule s(w);
        float seen{ 0.f };

        s.add<const Health, Position>("move", [](auto& q, CommandBuffer&, const World&) {
            q.each([](const Health& h, Position& p) { p.x += h.h; });
        });
        s.add<const Position>("read", [&seen](auto& q, CommandBuffer&, const World&) {
            q.each([&](const Position& p) { seen = p.x; });
        });

        s.run();
        CHECK(seen == 2.f && w.get<Position>(e).x == 2.f);
        s.run();
        CHECK(seen == 4.f);
    }

    // A system sees the structural changes of the previous ones, but not its own until the next frame
    {
        World w;
        for (int i{}; i < 5; ++i)
        {
            w.create(Health{ static_cast<float>(i) });       // i == 0 is dead
        }
        Swelter::Schedule s(w);
        std::size_t death_visits{ 0 };
        std::size_t render_visits{ 0 };

        s.add<const Health>("death", [&death_visits](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](Entity e, const Health& h) {
                ++death_visits;
                if (h.h <= 0.f) cmd.destroy(e);
            });
        });
        s.add<const Health>("render", [&render_visits](auto& q, CommandBuffer&, const World&) {
            q.each([&](const Health&) { ++render_visits; });
        });

        s.run();
        CHECK(death_visits == 5);                    // its own destroy is not applied yet
        CHECK(render_visits == 4);                   // registered later: the dead one is gone

        death_visits = render_visits = 0;
        s.run();
        CHECK(death_visits == 4 && render_visits == 4);
    }

    // Entities created by one system are visited by the next one in the same frame
    {
        World w;
        w.create(Health{ 1.f });
        Swelter::Schedule s(w);
        std::size_t positions{ 0 };

        s.add<const Health>("spawner", [](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](const Health&) { cmd.create(Position{ 3.f, 3.f }); });
        });
        s.add<const Position>("counter", [&positions](auto& q, CommandBuffer&, const World&) {
            positions = 0;
            q.each([&](const Position&) { ++positions; });
        });

        s.run();
        CHECK(positions == 1);
        s.run();
        CHECK(positions == 2);                       // one more every frame
    }

    // The const World& reads entities outside the query
    {
        World w;
        const Entity leader = w.create(Position{ 5.f, 0.f });
        const Entity follower = w.create(Health{ 0.f });
        Swelter::Schedule s(w);

        s.add<Position, Swelter::Without<Health>>("leader", [](auto& q, CommandBuffer&, const World&) {
            q.each([](Position& p) { p.x += 1.f; });
        });
        s.add<Health>("follow", [leader](auto& q, CommandBuffer&, const World& world) {
            q.each([&](Health& h) { h.h = world.get<Position>(leader).x; });
        });

        s.run();
        CHECK(w.get<Health>(follower).h == 6.f);         // the leader moved first
    }

    // State: a mutable lambda and a struct keep it between frames
    {
        World w;
        w.create(Health{ 1.f });
        w.create(Health{ 1.f });
        Swelter::Schedule s(w);
        int frames{ 0 };
        int counted{ 0 };

        s.add<const Health>("frames", [n = 0, &frames](auto&, CommandBuffer&, const World&) mutable { frames = ++n; });
        s.add<const Health>("count", CountHealth{ &counted });

        for (int i{}; i < 3; ++i) s.run();
        CHECK(frames == 3);
        CHECK(counted == 6);                         // 2 entities x 3 frames
    }

    // The buffer is reused every frame: create and destroy the same entity, nothing leaks
    {
        const int alive_before = Tracked::alive;
        {
            World w;
            w.create(Health{ 1.f });
            Swelter::Schedule s(w);

            s.add<const Health>("spawn", [](auto& q, CommandBuffer& cmd, const World&) {
                q.each([&](const Health&) { cmd.create(Position{}, Tracked{ 1 }, Name{ longName(1) }); });
            });
            s.add<const Position>("despawn", [](auto& q, CommandBuffer& cmd, const World&) {
                q.each([&](Entity e, const Position&) { cmd.destroy(e); });
            });

            for (int i{}; i < 10; ++i)
            {
                s.run();
                CHECK(Tracked::alive == alive_before);     // created and destroyed in the same frame
            }
        }
        CHECK(Tracked::alive == alive_before);
    }

    // Game scenario: physics, health and render over a mixed world, as in BM_GAMESCENARIO
    {
        World w;
        const std::size_t count = 3000;
        for (std::size_t i{}; i < count; ++i)
        {
            const float f = static_cast<float>(i);
            if (i % 3 == 0)      w.create(Position{ f, 0.f }, Health{ 1.f }, TPlayer{});
            else if (i % 3 == 1) w.create(Position{ f, 0.f }, Health{ 0.f });
            else                 w.create(Position{ f, 0.f });
        }

        Swelter::Schedule s(w);
        std::size_t rendered{ 0 };

        s.add<const Health, Position>("physics", [](auto& q, CommandBuffer&, const World&) {
            q.eachChunk([](std::span<const Entity>, std::span<const Health> hs, std::span<Position> ps) {
                for (std::size_t i{}; i < ps.size(); ++i) ps[i].y += hs[i].h;
            });
        });
        s.add<const Health, Swelter::Without<TPlayer>>("health", [](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](Entity e, const Health& h) {
                if (h.h <= 0.f) cmd.destroy(e);
            });
        });
        s.add<const Position>("render", [&rendered](auto& q, CommandBuffer&, const World&) {
            rendered = 0;
            q.each([&](const Position&) { ++rendered; });
        });

        s.run();
        CHECK(rendered == count - count / 3);       // the ones with Health 0 died before render

        std::size_t players{ 0 };
        w.query<const Position, Swelter::With<TPlayer>>().each([&](const Position& p) {
            ++players;
            CHECK(p.y == 1.f);
        });
        CHECK(players == count / 3);
    }
}


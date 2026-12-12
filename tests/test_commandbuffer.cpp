/**
 * @file test_commandbuffer.cpp
 * @brief Tests of the CommandArena and the CommandBuffer.
 */

#include "common.hpp"

// CommandArena: aligned memory from blocks that never move, reused after clear
TEST(CommandBuffer, CommandArena)
{
    using Swelter::detail::CommandArena;
    using Swelter::detail::BLOCK_SIZE;
    using Swelter::detail::BLOCK_ALIGN;

    auto addr = [](const void* p) { return reinterpret_cast<std::uintptr_t>(p); };

    // A new arena takes no memory: the first block comes with the first allocation
    {
        CommandArena arena;
        CHECK(arena.debugBlockCount() == 0);
        arena.clear();
        CHECK(arena.debugBlockCount() == 0);

        void* p = arena.allocate(8, 8);
        CHECK(arena.debugBlockCount() == 1 && addr(p) % BLOCK_ALIGN == 0);
    }

    // Alignment: every power of two up to BLOCK_ALIGN, mixed with odd sizes so the cursor is never aligned by chance
    {
        CommandArena arena;
        for (std::size_t align{ 1 }; align <= BLOCK_ALIGN; align *= 2)
        {
            void* odd = arena.allocate(3, 1);
            void* p = arena.allocate(5, align);
            CHECK(addr(p) % align == 0);
            CHECK(addr(p) >= addr(odd) + 3);
        }
        CHECK(arena.debugBlockCount() == 1);
    }

    // No overlaps: allocations in a row never step on each other
    {
        CommandArena arena;
        struct Range { std::uintptr_t begin; std::uintptr_t end; };
        std::vector<Range> ranges;
        const std::size_t sizes[]{ 1, 7, 16, 3, 64, 100, 8, 13 };
        const std::size_t aligns[]{ 1, 1, 16, 2, 64,   8, 8,  4 };
        for (std::size_t i{}; i < 200; ++i)
        {
            const std::size_t size = sizes[i % std::size(sizes)];
            const void* p = arena.allocate(size, aligns[i % std::size(aligns)]);
            ranges.push_back({ addr(p), addr(p) + size });
        }
        std::ranges::sort(ranges, {}, &Range::begin);
        for (std::size_t i{ 1 }; i < ranges.size(); ++i)
        {
            CHECK(ranges[i - 1].end <= ranges[i].begin);
        }
    }

    // Exact fit: a value of BLOCK_SIZE fills the first block, and the next one goes to a new block
    {
        CommandArena arena;
        void* full = arena.allocate(BLOCK_SIZE, BLOCK_ALIGN);
        CHECK(arena.debugBlockCount() == 1);
        void* next = arena.allocate(1, 1);
        CHECK(arena.debugBlockCount() == 2);
        CHECK(addr(next) % BLOCK_ALIGN == 0);
        CHECK(addr(next) < addr(full) || addr(next) >= addr(full) + BLOCK_SIZE);
    }

    // Several blocks: what was written in the first ones is still there, nothing moved
    {
        CommandArena arena;
        constexpr std::size_t SIZE = 100;
        std::vector<std::byte*> values;
        while (arena.debugBlockCount() < 3)
        {
            auto* p = static_cast<std::byte*>(arena.allocate(SIZE, 4));
            std::memset(p, static_cast<int>(values.size() % 256), SIZE);
            values.push_back(p);
        }
        CHECK(values.size() > 2 * (BLOCK_SIZE / SIZE));
        for (std::size_t i{}; i < values.size(); ++i)
        {
            for (std::size_t b{}; b < SIZE; ++b)
            {
                CHECK(values[i][b] == static_cast<std::byte>(i % 256));
            }
        }
    }

    // Reuse: after clear the same allocations get the same addresses, without new blocks
    {
        CommandArena arena;
        auto run = [&]() {
            std::vector<void*> ptrs;
            for (std::size_t i{}; i < 1000; ++i)
            {
                ptrs.push_back(arena.allocate(24 + (i % 5) * 8, 8));
            }
            return ptrs;
            };
        const std::vector<void*> first = run();
        const std::size_t blocks = arena.debugBlockCount();
        CHECK(blocks > 1);

        for (int frame{}; frame < 3; ++frame)
        {
            arena.clear();
            const std::vector<void*> again = run();
            CHECK(again == first);
            CHECK(arena.debugBlockCount() == blocks);
        }
    }

    // Objects that point to themselves (std::string with SSO) keep working when more blocks are added
    {
        CommandArena arena;
        auto* small = std::construct_at(static_cast<std::string*>(arena.allocate(sizeof(std::string), alignof(std::string))), "hola");
        auto* large = std::construct_at(static_cast<std::string*>(arena.allocate(sizeof(std::string), alignof(std::string))), longName(7));

        while (arena.debugBlockCount() < 4)
        {
            arena.allocate(512, 8);
        }
        CHECK(*small == "hola" && *large == longName(7));

        // The arena doesn't destroy anything: it is up to the caller, before clear
        std::destroy_at(small);
        std::destroy_at(large);
        arena.clear();
    }

    // Moving the arena keeps the blocks and their addresses
    {
        CommandArena a;
        auto* p = static_cast<int*>(a.allocate(sizeof(int), alignof(int)));
        *p = 42;

        CommandArena b = std::move(a);
        CHECK(b.debugBlockCount() == 1 && *p == 42);
        void* q = b.allocate(sizeof(int), alignof(int));
        CHECK(addr(q) == addr(p) + sizeof(int));

        CommandArena c;
        c = std::move(b);
        CHECK(c.debugBlockCount() == 1 && *p == 42);
    }

    // A moved-from arena is like a new one and can be used again, even if it was past its first block
    {
        CommandArena a;
        while (a.debugBlockCount() < 3)
        {
            a.allocate(512, 8);
        }
        CommandArena b = std::move(a);
        CHECK(b.debugBlockCount() == 3);

        CHECK(a.debugBlockCount() == 0);
        void* p = a.allocate(16, 16);
        CHECK(a.debugBlockCount() == 1);
        void* q = a.allocate(16, 16);
        CHECK(addr(q) == addr(p) + 16);
    }
}

// CommandBuffer: each operation on its own. Nothing changes in the world until apply()
TEST(CommandBuffer, Operations)
{
    using Swelter::Entity;

    // create: the id is reserved at once, the entity gets its row in apply()
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{ 1.f, 2.f }, Health{ 3.f });
        CHECK(w.valid(e) && !w.isLive(e));

        cb.apply();
        CHECK(w.valid(e) && w.isLive(e));
        CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        CHECK(w.get<Health>(e).h == 3.f);
        CHECK(w.has<Position>(e) && w.has<Health>(e) && !w.has<Name>(e));
    }

    // create: lvalues are copied, non trivial components and tags work, no components means the root archetype
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        Position p{ 5.f, 6.f };
        const Entity e_lvalue = cb.create(p);
        const Entity e_name = cb.create(Name{ longName(1) });
        const Entity e_tag = cb.create(Position{}, TPlayer{});
        const Entity e_empty = cb.create();
        cb.apply();

        CHECK(w.get<Position>(e_lvalue).x == 5.f && w.get<Position>(e_lvalue).y == 6.f && p.x == 5.f);
        CHECK(w.get<Name>(e_name).s == longName(1));
        CHECK(w.has<TPlayer>(e_tag) && w.has<Position>(e_tag));
        CHECK(w.isLive(e_empty) && !w.has<Position>(e_empty));
        CHECK(w.debugArchetypeOf(e_empty) == 0);
    }

    // create with several components goes straight to the final archetype: no intermediate ones
    // and the order of the arguments doesn't matter
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const auto archetypes_before = w.debugArchetypeCount();
        const Entity e = cb.create(Position{}, Health{}, Name{ longName(1) });
        cb.apply();
        CHECK(w.debugArchetypeCount() == archetypes_before + 1);

        const Entity e_swapped = cb.create(Name{ longName(2) }, Position{}, Health{});
        cb.apply();
        CHECK(w.debugArchetypeCount() == archetypes_before + 1);
        CHECK(w.debugArchetypeOf(e_swapped) == w.debugArchetypeOf(e));
    }

    // destroy: the entity lives until apply()
    {
        const int alive_before = Tracked::alive;
        {
            Swelter::World w;
            const Entity e = w.create(Position{}, Tracked{ 1 });
            const Entity other = w.create(Position{}, Tracked{ 2 });
            Swelter::CommandBuffer cb(w);

            cb.destroy(e);
            CHECK(w.valid(e));
            CHECK(Tracked::alive == alive_before + 2);

            cb.apply();
            CHECK(!w.valid(e) && w.valid(other));
            CHECK(Tracked::alive == alive_before + 1);
            CHECK(w.get<Tracked>(other).value == 2);       // the last row filled the hole
        }
        CHECK(Tracked::alive == alive_before);
    }

    // remove: the component stays until apply(), the others keep their values
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f }, Health{ 3.f }, Name{ longName(1) });
        Swelter::CommandBuffer cb(w);

        cb.remove<Health>(e);
        CHECK(w.has<Health>(e));

        cb.apply();
        CHECK(!w.has<Health>(e));
        CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        CHECK(w.get<Name>(e).s == longName(1));

        // Several at once: one move
        cb.remove<Position, Name>(e);
        cb.apply();
        CHECK(!w.has<Position>(e) && !w.has<Name>(e));
    }

    // Tags: no data is stored, but has() sees them
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 4.f, 4.f });
        Swelter::CommandBuffer cb(w);

        cb.add(e, TPlayer{});
        CHECK(!w.has<TPlayer>(e));
        cb.apply();
        CHECK(w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);

        cb.remove<TPlayer>(e);
        cb.apply();
        CHECK(!w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);
    }
}

// CommandBuffer: add. The value waits in the arena and is moved into the world in apply()
TEST(CommandBuffer, Add)
{
    using Swelter::Entity;

    // Components the entity doesn't have: they are constructed, the others keep their values
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        Swelter::CommandBuffer cb(w);

        cb.add(e, Health{ 5.f }, Name{ longName(7) });
        CHECK(!w.has<Health>(e) && !w.has<Name>(e));

        cb.apply();
        CHECK(w.get<Health>(e).h == 5.f && w.get<Name>(e).s == longName(7));
        CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
    }

    // A component the entity already has: its value is replaced
    {
        Swelter::World w;
        const Entity e = w.create(Position{}, Name{ longName(1) });
        Swelter::CommandBuffer cb(w);

        cb.add(e, Name{ longName(2) });
        CHECK(w.get<Name>(e).s == longName(1));

        cb.apply();
        CHECK(w.get<Name>(e).s == longName(2));
    }

    const int alive_before = Tracked::alive;

    // Overlapping bundle: Tracked is assigned, Health is constructed, Position keeps its value
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f }, Tracked{ 1 });
        Swelter::CommandBuffer cb(w);
        CHECK(Tracked::alive == alive_before + 1);

        cb.add(e, Tracked{ 2 }, Health{ 5.f });
        CHECK(Tracked::alive == alive_before + 2);     // the new value waits in the buffer

        cb.apply();
        CHECK(Tracked::alive == alive_before + 1);     // moved into the world, the one in the buffer is destroyed
        CHECK(w.get<Tracked>(e).value == 2 && w.get<Health>(e).h == 5.f);
        CHECK(w.get<Position>(e).x == 1.f);
    }
    CHECK(Tracked::alive == alive_before);

    // Non assignable component: rebuilt in place
    {
        const int fixed_before = Fixed::alive;
        {
            Swelter::World w;
            const Entity e = w.create(Position{}, Fixed{ 1 });
            Swelter::CommandBuffer cb(w);

            cb.add(e, Fixed{ 2 });
            CHECK(Fixed::alive == fixed_before + 2);

            cb.apply();
            CHECK(w.get<Fixed>(e).value == 2);
            CHECK(Fixed::alive == fixed_before + 1);
        }
        CHECK(Fixed::alive == fixed_before);
    }

    // Every component of the bundle already exists: values replaced, the entity stays where it is
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 1.f }, Health{ 1.f });
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
        Swelter::CommandBuffer cb(w);

        cb.add(e, Health{ 9.f }, Position{ 8.f, 7.f });
        cb.apply();
        CHECK(w.debugArchetypeOf(e) == arch);
        CHECK(w.get<Health>(e).h == 9.f);
        CHECK(w.get<Position>(e).x == 8.f && w.get<Position>(e).y == 7.f);
    }

    // lvalues are copied, the originals are untouched
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer cb(w);

        const Health h{ 3.f };
        cb.add(e, h);
        cb.apply();
        CHECK(w.get<Health>(e).h == 3.f && h.h == 3.f);
    }
}

// CommandBuffer: the commands are applied in the order they were recorded
TEST(CommandBuffer, Order)
{
    using Swelter::Entity;

    const int alive_before = Tracked::alive;

    // Commands on an entity created in the same buffer
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{ 1.f, 1.f });
        cb.add(e, Health{ 2.f });
        cb.add(e, Health{ 3.f });         // the last one wins
        cb.remove<Position>(e);
        cb.apply();

        CHECK(w.isLive(e) && w.has<Health>(e) && !w.has<Position>(e));
        CHECK(w.get<Health>(e).h == 3.f);
    }

    // add then remove of the same component, with a value that owns memory
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer cb(w);

        cb.add(e, Name{ longName(1) });
        cb.remove<Name>(e);
        cb.apply();
        CHECK(!w.has<Name>(e));
    }

    // create then destroy in the same buffer
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{}, Tracked{ 1 });
        cb.destroy(e);
        cb.apply();
        CHECK(!w.valid(e));
        CHECK(Tracked::alive == alive_before);
    }

    // Commands on an entity destroyed before: ignored, and their values are still destroyed (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{}, Tracked{ 1 });
        Swelter::CommandBuffer cb(w);

        cb.destroy(e);
        cb.add(e, Tracked{ 2 });
        cb.add(e, Name{ longName(1) });
        CHECK(Tracked::alive == alive_before + 2);

        cb.apply();
        CHECK(!w.valid(e));
        CHECK(Tracked::alive == alive_before);
    }

    // Several commands destroy the same entity, as when two hits kill it in the same frame
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        const Entity other = w.create(Position{ 9.f, 9.f });
        Swelter::CommandBuffer cb(w);

        cb.destroy(e);
        cb.destroy(e);
        cb.apply();
        CHECK(!w.valid(e) && w.valid(other) && w.get<Position>(other).x == 9.f);
    }

    // Removing a component the entity doesn't have changes nothing (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        Swelter::CommandBuffer cb(w);

        cb.remove<Health>(e);
        cb.apply();
        CHECK(w.isLive(e) && w.get<Position>(e).x == 1.f && !w.has<Health>(e));
    }

    // A reserved entity destroyed directly before apply(): create is ignored and its values destroyed (this prints a warning)
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{}, Tracked{ 1 }, Name{ longName(1) });
        w.destroy(e);
        CHECK(!w.valid(e));
        CHECK(Tracked::alive == alive_before + 1);     // the value still waits in the buffer

        cb.apply();
        CHECK(!w.valid(e));
        CHECK(Tracked::alive == alive_before);
    }

    // A reserved entity destroyed directly and the buffer discarded: its id is not released twice
    {
        Swelter::World w;
        Entity e = Swelter::NULL_ENTITY;
        {
            Swelter::CommandBuffer cb(w);
            e = cb.create(Position{}, Tracked{ 1 });
            w.destroy(e);
        }                                                       // discard() must skip the dead entity
        CHECK(Tracked::alive == alive_before);

        // The index is in the free list only once: two new entities get different indices
        const Entity a = w.create();
        const Entity b = w.create();
        CHECK(a.index == e.index && a.generation == e.generation + 1);
        CHECK(b.index != a.index);
    }

    CHECK(Tracked::alive == alive_before);
}

// CommandBuffer: lifetime of the buffer and of the values it holds, and the reason it exists
TEST(CommandBuffer, Lifetime)
{
    using Swelter::Entity;

    const int alive_before = Tracked::alive;

    // Discarded without apply: the pending values are destroyed and the entity is untouched (may print a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        {
            Swelter::CommandBuffer cb(w);
            cb.add(e, Tracked{ 1 });
            cb.add(e, Name{ longName(1) });
            CHECK(Tracked::alive == alive_before + 1);
        }
        CHECK(Tracked::alive == alive_before);
        CHECK(!w.has<Tracked>(e) && !w.has<Name>(e) && w.get<Position>(e).x == 1.f);
    }

    // Discarded without apply: the ids reserved by create are released and reused
    {
        Swelter::World w;
        Entity reserved = Swelter::NULL_ENTITY;
        {
            Swelter::CommandBuffer cb(w);
            reserved = cb.create(Position{}, Tracked{ 1 });
            CHECK(w.valid(reserved));
            CHECK(Tracked::alive == alive_before + 1);
        }
        CHECK(!w.valid(reserved));
        CHECK(Tracked::alive == alive_before);

        const Entity reused = w.create();
        CHECK(reused.index == reserved.index && reused.generation == reserved.generation + 1);
    }

    // Applied and then destroyed: nothing is destroyed twice
    {
        Swelter::World w;
        Entity e = Swelter::NULL_ENTITY;
        {
            Swelter::CommandBuffer cb(w);
            e = cb.create(Position{}, Tracked{ 1 }, Name{ longName(1) });
            cb.apply();
        }
        CHECK(w.valid(e) && w.isLive(e));
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Name>(e).s == longName(1));
    }
    CHECK(Tracked::alive == alive_before);

    // The same buffer is reused frame after frame
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);
        for (int frame{}; frame < 5; ++frame)
        {
            const Entity e = cb.create(Position{ static_cast<float>(frame), 0.f }, Name{ longName(static_cast<std::size_t>(frame)) }, Tracked{ frame });
            cb.apply();
            CHECK(w.get<Position>(e).x == static_cast<float>(frame));
            CHECK(w.get<Name>(e).s == longName(static_cast<std::size_t>(frame)));
            CHECK(Tracked::alive == alive_before + 1);

            cb.destroy(e);
            cb.apply();
            CHECK(!w.valid(e));
            CHECK(Tracked::alive == alive_before);
        }
    }

    // Many commands: the values fill several blocks of the arena and none of them moves
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);
        const std::size_t count = 3000;

        std::vector<Entity> es;
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(cb.create(Position{ static_cast<float>(i), 0.f }, Name{ longName(i) }));
        }
        cb.apply();

        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
        }

        // The same with add, over entities in several chunks
        for (std::size_t i{}; i < count; ++i)
        {
            cb.add(es[i], Health{ static_cast<float>(i) }, Name{ longName(i + 1) });
        }
        cb.apply();

        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.get<Health>(es[i]).h == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i + 1));
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
        }
    }
    CHECK(Tracked::alive == alive_before);

    // The reason it exists: destroying inside each skips nothing and invalidates nothing
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);
        const std::size_t count = 3000;      // several chunks of {Position, Name}

        std::vector<Entity> es;
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Name{ longName(i) }));
        }

        auto q = w.query<const Position>();
        std::size_t visited{ 0 };
        q.each([&](Entity e, const Position& p) {
            ++visited;
            if (static_cast<std::size_t>(p.x) % 3 == 0)
            {
                cb.destroy(e);
            }
            });
        CHECK(visited == count);                    // every entity is visited exactly once

        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.valid(es[i]));                  // nothing is destroyed during the iteration
        }

        cb.apply();
        for (std::size_t i{}; i < count; ++i)
        {
            const bool kept = i % 3 != 0;
            CHECK(w.valid(es[i]) == kept);
            if (!kept) continue;
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
        }
    }

    // Structural changes of any kind can be recorded inside each: add, remove and create
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);
        const std::size_t count = 500;

        std::vector<Entity> es;
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }));
        }

        std::vector<Entity> spawned;
        auto q = w.query<const Position>();
        q.each([&](Entity e, const Position& p) {
            cb.add(e, Health{ p.x });
            spawned.push_back(cb.create(Position{ p.x, 1.f }));
            });
        CHECK(spawned.size() == count);

        cb.apply();
        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.get<Health>(es[i]).h == static_cast<float>(i));
            CHECK(w.isLive(spawned[i]) && w.get<Position>(spawned[i]).y == 1.f);
        }
    }
}

// CommandBuffer: move construction and move assignment. The pending commands travel with the
// values, which live in arena blocks that never move.
TEST(CommandBuffer, Move)
{
    using Swelter::Entity;

    const int alive_before = Tracked::alive;

    // Move construction: nothing is copied, rebuilt or destroyed, and the values keep their addresses
    {
        Swelter::World w;
        const Entity existing = w.create(Position{ 1.f, 2.f });
        {
            Swelter::CommandBuffer a(w);
            // A short string points to itself: it would break if the bytes of the arena were copied
            const Entity created = a.create(Position{ 3.f, 4.f }, Tracked{ 1 }, Name{ std::string{ "hi" } });
            a.add(existing, Tracked{ 2 });
            CHECK(Tracked::alive == alive_before + 2);

            Swelter::CommandBuffer b(std::move(a));
            CHECK(Tracked::alive == alive_before + 2);

            b.apply();
            CHECK(w.isLive(created) && w.get<Name>(created).s == "hi" && w.get<Position>(created).x == 3.f);
            CHECK(w.get<Tracked>(created).value == 1 && w.get<Tracked>(existing).value == 2);
            CHECK(Tracked::alive == alive_before + 2);

            // The moved-from buffer is empty, still bound to the same world, and can be reused
            a.apply();
            CHECK(Tracked::alive == alive_before + 2);
            const Entity again = a.create(Position{ 5.f, 5.f });
            a.apply();
            CHECK(w.isLive(again) && w.get<Position>(again).x == 5.f);
        }
    }
    CHECK(Tracked::alive == alive_before);

    // Move assignment over an empty buffer
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer a(w);
        Swelter::CommandBuffer b(w);

        a.add(e, Health{ 7.f });
        b = std::move(a);
        b.apply();
        CHECK(w.has<Health>(e) && w.get<Health>(e).h == 7.f);

        // The moved-from buffer is still usable
        a.add(e, Health{ 8.f });
        a.apply();
        CHECK(w.get<Health>(e).h == 8.f);
    }

    // Move assignment over a buffer with pending commands: they are discarded (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        {
            Swelter::CommandBuffer a(w);
            Swelter::CommandBuffer b(w);

            const Entity lost = b.create(Position{}, Tracked{ 1 });
            a.add(e, Tracked{ 2 });
            CHECK(Tracked::alive == alive_before + 2);

            b = std::move(a);
            CHECK(!w.valid(lost));                     // its reserved id was released
            CHECK(Tracked::alive == alive_before + 1); // its value was destroyed, the one from a survives

            b.apply();
            CHECK(w.get<Tracked>(e).value == 2);
            CHECK(Tracked::alive == alive_before + 1);
        }
    }
    CHECK(Tracked::alive == alive_before);

    // Self move assignment does nothing
    {
        Swelter::World w;
        Swelter::CommandBuffer a(w);
        Swelter::CommandBuffer& alias = a;      // through a reference, to avoid the self-move warning

        const Entity e = a.create(Position{ 6.f, 6.f }, Tracked{ 1 });
        a = std::move(alias);
        CHECK(Tracked::alive == alive_before + 1);     // still pending, nothing was discarded

        a.apply();
        CHECK(w.isLive(e) && w.get<Tracked>(e).value == 1);
    }
    CHECK(Tracked::alive == alive_before);

    // Buffers in a vector: growing it moves the buffers that were already there, with their pending commands
    {
        Swelter::World w;
        std::vector<Swelter::CommandBuffer> buffers;

        buffers.emplace_back(w);
        const Entity e = buffers[0].create(Position{ 1.f, 1.f }, Name{ std::string{ "hi" } }, Tracked{ 1 });
        for (int i{}; i < 8; ++i)
        {
            buffers.emplace_back(w);        // reallocates several times
        }

        buffers[0].apply();
        CHECK(w.isLive(e) && w.get<Name>(e).s == "hi" && w.get<Position>(e).x == 1.f);
        CHECK(Tracked::alive == alive_before + 1);
    }
    CHECK(Tracked::alive == alive_before);
}


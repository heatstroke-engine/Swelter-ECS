/**
 * @file test_query.cpp
 * @brief Tests of the queries: terms, access modes, matching, cache, eachChunk and each.
 */

#include "common.hpp"

// Position of an archetype of the world in the cache of a query, or SIZE_MAX if the query didn't match it
template<typename Q>
std::size_t matchedIndex(const Q& q, const Swelter::World& w, const Swelter::ArchetypeId_t id)
{
    for (std::size_t i{}; i < q.debugMatchedCount(); ++i)
    {
        if (&q.debugMatchedArchetype(i) == &w.debugArchetype(id))
        {
            return i;
        }
    }
    return SIZE_MAX;
}

// Query: data terms and access modes. T is a write, const T a read, With/Without neither
TEST(Query, AccessModes)
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::CmpRegistry;

    Swelter::World w;

    auto q = w.query<Position, const Health, With<TPlayer>, Without<Name>>();
    static_assert(Swelter::detail::is_same_v<decltype(q)::Data_t, Swelter::detail::Typelist<Position, const Health>>);

    CHECK(q.getWrites().count() == 1 && q.getWrites().test(CmpRegistry::id<Position>()));
    CHECK(q.getReads().count() == 1 && q.getReads().test(CmpRegistry::id<Health>()));
    CHECK(!q.getReads().test(CmpRegistry::id<TPlayer>()) && !q.getWrites().test(CmpRegistry::id<TPlayer>()));
    CHECK(!q.getReads().test(CmpRegistry::id<Name>()) && !q.getWrites().test(CmpRegistry::id<Name>()));

    // Only reads
    auto q_read = w.query<const Position, const Health>();
    CHECK(q_read.getWrites().none() && q_read.getReads().count() == 2);

    // Only filters: no data and no access
    auto q_filter = w.query<With<TPlayer>, Without<Name>>();
    static_assert(Swelter::detail::is_same_v<decltype(q_filter)::Data_t, Swelter::detail::Typelist<>>);
    CHECK(q_filter.getReads().none() && q_filter.getWrites().none());
}

// Query: required terms, With and Without against several archetypes
TEST(Query, Match)
{
    using Swelter::With;
    using Swelter::Without;

    Swelter::World w;
    const Swelter::Entity e_p = w.create(Position{ 1.f, 2.f });
    const Swelter::Entity e_ph = w.create(Position{}, Health{});
    const Swelter::Entity e_pht = w.create(Position{}, Health{}, TPlayer{});
    const Swelter::Entity e_phn = w.create(Position{}, Health{}, Name{ "a" });
    const Swelter::Entity e_h = w.create(Health{});

    const Swelter::ArchetypeId_t a_p = w.debugArchetypeOf(e_p);
    const Swelter::ArchetypeId_t a_ph = w.debugArchetypeOf(e_ph);
    const Swelter::ArchetypeId_t a_pht = w.debugArchetypeOf(e_pht);
    const Swelter::ArchetypeId_t a_phn = w.debugArchetypeOf(e_phn);
    const Swelter::ArchetypeId_t a_h = w.debugArchetypeOf(e_h);
    const Swelter::ArchetypeId_t root = Swelter::World::ROOT_ARCHETYPE;

    // Root + the 5 created ones: create goes straight from the root, without intermediate archetypes
    CHECK(w.debugArchetypeCount() == 6);

    // One required term: every archetype with Position, even if it has more components
    {
        auto q = w.query<Position>();
        CHECK(q.debugMatchedCount() == 4);
        CHECK(matchedIndex(q, w, a_p) != SIZE_MAX);
        CHECK(matchedIndex(q, w, a_ph) != SIZE_MAX);
        CHECK(matchedIndex(q, w, a_pht) != SIZE_MAX);
        CHECK(matchedIndex(q, w, a_phn) != SIZE_MAX);
        CHECK(matchedIndex(q, w, a_h) == SIZE_MAX);
        CHECK(matchedIndex(q, w, root) == SIZE_MAX);
    }

    // Several required terms
    {
        auto q = w.query<Position, const Health>();
        CHECK(q.debugMatchedCount() == 3);
        CHECK(matchedIndex(q, w, a_p) == SIZE_MAX);
        CHECK(matchedIndex(q, w, a_h) == SIZE_MAX);
    }

    // With: required tag
    {
        auto q = w.query<Position, With<TPlayer>>();
        CHECK(q.debugMatchedCount() == 1);
        CHECK(matchedIndex(q, w, a_pht) == 0);
    }

    // Without: excludes the archetypes that have it
    {
        auto q = w.query<Position, Without<Name>>();
        CHECK(q.debugMatchedCount() == 3);
        CHECK(matchedIndex(q, w, a_phn) == SIZE_MAX);
    }

    // Everything at once
    {
        auto q = w.query<const Position, Health, With<TPlayer>, Without<Name>>();
        CHECK(q.debugMatchedCount() == 1);
        CHECK(matchedIndex(q, w, a_pht) == 0);
    }

    // With of a component that is not a tag: required without data
    {
        auto q = w.query<With<Position>, Health>();
        CHECK(q.debugMatchedCount() == 3);
        CHECK(matchedIndex(q, w, a_h) == SIZE_MAX);
    }

    // Only Without: the root matches too
    {
        auto q = w.query<Without<Name>>();
        CHECK(q.debugMatchedCount() == 5);
        CHECK(matchedIndex(q, w, root) != SIZE_MAX);
        CHECK(matchedIndex(q, w, a_phn) == SIZE_MAX);
    }

    // No archetype matches
    {
        auto q = w.query<Position, With<Name>, Without<Health>>();
        CHECK(q.debugMatchedCount() == 0);
    }
}

// Query: each data term gets its own column, in the order of the query and not of the IDs
TEST(Query, Columns)
{
    using Swelter::With;

    Swelter::World w;
    const Swelter::Entity e0 = w.create(Position{ 1.f, 2.f }, Health{ 3.f }, Name{ "x" }, TPlayer{});
    const Swelter::Entity e1 = w.create(Position{ 4.f, 5.f }, Health{ 6.f }, Name{ "y" }, TPlayer{});
    const Swelter::ArchetypeId_t id = w.debugArchetypeOf(e0);
    const Swelter::Archetype& arch = w.debugArchetype(id);

    auto q_hp = w.query<Health, Position>();
    auto q_ph = w.query<Position, Health>();
    const std::size_t i_hp = matchedIndex(q_hp, w, id);
    const std::size_t i_ph = matchedIndex(q_ph, w, id);
    CHECK(i_hp != SIZE_MAX && i_ph != SIZE_MAX);

    // The same two columns, in opposite order: one of the two queries is in the reverse order of the IDs
    CHECK(q_hp.debugColumn(i_hp, 0) == q_ph.debugColumn(i_ph, 1));
    CHECK(q_hp.debugColumn(i_hp, 1) == q_ph.debugColumn(i_ph, 0));
    CHECK(q_hp.debugColumn(i_hp, 0) != q_hp.debugColumn(i_hp, 1));

    // The columns point to the right data: row 0 is e0 and row 1 is e1
    {
        const auto* hp = static_cast<const Health*>(arch.getColumn(0, q_hp.debugColumn(i_hp, 0)));
        const auto* pos = static_cast<const Position*>(arch.getColumn(0, q_hp.debugColumn(i_hp, 1)));
        CHECK(hp == &w.get<Health>(e0) && pos == &w.get<Position>(e0));
        CHECK(hp[1].h == 6.f && pos[1].x == 4.f && pos[1].y == 5.f);
        CHECK(&hp[1] == &w.get<Health>(e1));
    }

    // Tags in the middle don't take a slot: Name is term 0 and Health is term 1
    {
        auto q = w.query<Name, With<TPlayer>, const Health>();
        const std::size_t i = matchedIndex(q, w, id);
        CHECK(i != SIZE_MAX);

        const auto* name = static_cast<const Name*>(arch.getColumn(0, q.debugColumn(i, 0)));
        const auto* hp = static_cast<const Health*>(arch.getColumn(0, q.debugColumn(i, 1)));
        CHECK(name == &w.get<Name>(e0) && name[1].s == "y");
        CHECK(hp == &w.get<Health>(e0));
    }

    // The same query in another archetype resolves other columns
    {
        const Swelter::Entity e2 = w.create(Health{ 7.f }, Position{ 8.f, 9.f });
        auto q = w.query<Health, Position>();
        const Swelter::ArchetypeId_t id2 = w.debugArchetypeOf(e2);
        const Swelter::Archetype& arch2 = w.debugArchetype(id2);
        const std::size_t i = matchedIndex(q, w, id2);
        CHECK(i != SIZE_MAX && q.debugMatchedCount() == 2);

        const auto* hp = static_cast<const Health*>(arch2.getColumn(0, q.debugColumn(i, 0)));
        const auto* pos = static_cast<const Position*>(arch2.getColumn(0, q.debugColumn(i, 1)));
        CHECK(hp == &w.get<Health>(e2) && hp->h == 7.f);
        CHECK(pos == &w.get<Position>(e2) && pos->x == 8.f);
    }
}

// Query: the cache only looks at the archetypes created since the last update
TEST(Query, Incremental)
{
    using Swelter::With;

    Swelter::World w;

    // Created before any archetype that matches
    auto q = w.query<Position, With<TPlayer>>();
    CHECK(q.debugMatchedCount() == 0);

    // A new matching archetype is not seen until the next update
    const Swelter::Entity a = w.create(Position{}, TPlayer{});
    CHECK(q.debugMatchedCount() == 0);
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 1);
    CHECK(matchedIndex(q, w, w.debugArchetypeOf(a)) == 0);

    // Updating again without new archetypes adds nothing
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 1);

    // A new archetype that doesn't match
    w.create(Position{});
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 1);

    // A second matching one is added after the first
    const Swelter::Entity b = w.create(Position{}, Health{}, TPlayer{});
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 2);
    CHECK(matchedIndex(q, w, w.debugArchetypeOf(b)) == 1);

    // More entities in archetypes that already exist: nothing new
    w.create(Position{}, TPlayer{});
    w.add(a, Health{});
    CHECK(w.debugArchetypeOf(a) == w.debugArchetypeOf(b));
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 2);

    // Archetypes created by add and remove are found too
    w.add(a, Name{ "n" });
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 3);
    CHECK(matchedIndex(q, w, w.debugArchetypeOf(a)) == 2);

    w.remove<TPlayer>(a);
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 3);

    // Archetypes are never deleted: the cache keeps them even when they are empty
    w.destroy(a);
    w.destroy(b);
    q.debugUpdate();
    CHECK(q.debugMatchedCount() == 3);

    // A query created later sees every archetype at once, in the same order
    auto q_late = w.query<Position, With<TPlayer>>();
    CHECK(q_late.debugMatchedCount() == 3);
    for (std::size_t i{}; i < 3; ++i)
    {
        CHECK(&q_late.debugMatchedArchetype(i) == &q.debugMatchedArchetype(i));
    }
}

// Query::eachChunk: one call per non-empty chunk, with the entities and one span per data term in the order of the query
TEST(Query, EachChunk)
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::Entity;

    // Basic: every entity is visited once, and the spans have the size of the chunk
    {
        Swelter::World w;
        w.create(Position{}, Health{});
        w.create(Position{}, Health{});
        w.create(Position{}, Health{});

        auto q = w.query<Position, Health>();
        std::size_t visited{ 0 };
        std::size_t calls{ 0 };
        q.eachChunk([&](std::span<const Entity> es, std::span<Position> pos, std::span<Health> hp) {
            CHECK(!es.empty() && pos.size() == es.size() && hp.size() == es.size());
            visited += es.size();
            ++calls;
            });
        CHECK(visited == 3 && calls == 1);
    }

    // Span types: T gives span<T>, const T gives span<const T>, and the order is the one of the query
    {
        Swelter::World w;
        w.create(Position{}, Health{}, TPlayer{});

        auto q = w.query<const Health, With<TPlayer>, Position>();
        std::size_t calls{ 0 };
        q.eachChunk([&](auto es, auto hp, auto pos) {
            static_assert(std::is_same_v<decltype(es), std::span<const Entity>>);
            static_assert(std::is_same_v<decltype(hp), std::span<const Health>>);
            static_assert(std::is_same_v<decltype(pos), std::span<Position>>);
            ++calls;
            });
        CHECK(calls == 1);
    }

    // Row i of every span belongs to entity es[i], also when the query order is the reverse of the IDs
    {
        Swelter::World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ static_cast<float>(100 + i) });
        }

        auto check = [&](std::span<const Entity> es, std::span<Health> hp, std::span<Position> pos) {
            for (std::size_t i{}; i < es.size(); ++i)
            {
                CHECK(&hp[i] == &w.get<Health>(es[i]));
                CHECK(&pos[i] == &w.get<Position>(es[i]));
                CHECK(hp[i].h == pos[i].x + 100.f);
            }
            };
        auto q_hp = w.query<Health, Position>();
        q_hp.eachChunk(check);

        auto q_ph = w.query<Position, Health>();
        q_ph.eachChunk([&](std::span<const Entity> es, std::span<Position> pos, std::span<Health> hp) {
            check(es, hp, pos);
            });
    }

    // Writes through a span are seen later with get, and const terms are read correctly
    {
        Swelter::World w;
        const Entity a = w.create(Position{ 1.f, 1.f }, Health{ 10.f });
        const Entity b = w.create(Position{ 2.f, 2.f }, Health{ 20.f });

        auto q = w.query<Position, const Health>();
        q.eachChunk([](std::span<const Entity> es, std::span<Position> pos, std::span<const Health> hp) {
            for (std::size_t i{}; i < es.size(); ++i)
            {
                pos[i].x += hp[i].h;
            }
            });
        CHECK(w.get<Position>(a).x == 11.f && w.get<Position>(a).y == 1.f);
        CHECK(w.get<Position>(b).x == 22.f && w.get<Health>(b).h == 20.f);
    }

    // Several archetypes and several chunks: each matching entity is visited exactly once
    {
        Swelter::World w;
        constexpr std::size_t N_PH = 3000;
        constexpr std::size_t N_PHT = 3000;
        constexpr std::size_t N_PHN = 500;
        constexpr std::size_t N_P = 1000;   // doesn't match: no Health

        std::vector<Entity> matching;
        for (std::size_t i{}; i < N_PH; ++i)  matching.push_back(w.create(Position{}, Health{ 1.f }));
        for (std::size_t i{}; i < N_PHT; ++i) matching.push_back(w.create(Position{}, Health{ 1.f }, TPlayer{}));
        for (std::size_t i{}; i < N_PHN; ++i) matching.push_back(w.create(Position{}, Health{ 1.f }, Name{ "n" }));
        for (std::size_t i{}; i < N_P; ++i)   w.create(Position{});

        std::vector<int> seen;
        std::size_t calls{ 0 };
        auto q = w.query<Position, const Health>();
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>, std::span<const Health> hp) {
            ++calls;
            for (std::size_t i{}; i < es.size(); ++i)
            {
                if (es[i].index >= seen.size()) seen.resize(es[i].index + 1, 0);
                ++seen[es[i].index];
                CHECK(hp[i].h == 1.f);
            }
            });

        // 3000 entities don't fit in one chunk, so there are more calls than archetypes
        CHECK(calls > 3);
        for (const Entity e : matching)
        {
            CHECK(e.index < seen.size() && seen[e.index] == 1);
        }
        std::size_t total{ 0 };
        for (const int s : seen) total += static_cast<std::size_t>(s);
        CHECK(total == N_PH + N_PHT + N_PHN);

        // With a Without, the excluded archetype is skipped
        std::size_t visited{ 0 };
        auto q_without = w.query<const Position, Without<TPlayer>>();
        q_without.eachChunk([&](std::span<const Entity> es, std::span<const Position>) { visited += es.size(); });
        CHECK(visited == N_PH + N_PHN + N_P);
    }

    // Empty archetypes are skipped: no call with zero entities
    {
        Swelter::World w;
        const Entity a = w.create(Position{}, Name{ "a" });
        const Entity b = w.create(Position{}, Name{ "b" }, TPlayer{});

        auto q = w.query<Position, With<Name>>();
        w.destroy(a);
        w.remove<Name>(b);

        std::size_t calls{ 0 };
        q.eachChunk([&](std::span<const Entity>, std::span<Position>) { ++calls; });
        CHECK(calls == 0);
        // The archetypes are still in the cache, they are only skipped
        CHECK(q.debugMatchedCount() == 2);
    }

    // Only filters: the function receives only the entities
    {
        Swelter::World w;
        w.create(Position{}, TPlayer{});
        w.create(Health{}, TPlayer{});
        w.create(Position{});

        auto q = w.query<With<TPlayer>>();
        std::size_t visited{ 0 };
        q.eachChunk([&](std::span<const Entity> es) { visited += es.size(); });
        CHECK(visited == 2);
    }

    // A query created before the entities sees them: eachChunk updates the cache first
    {
        Swelter::World w;
        auto q = w.query<Position>();
        w.create(Position{});
        w.create(Position{}, Health{});

        std::size_t visited{ 0 };
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>) { visited += es.size(); });
        CHECK(visited == 2);

        // And running it again visits the same entities, not twice as many
        visited = 0;
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>) { visited += es.size(); });
        CHECK(visited == 2);
    }
}

// Query::each: one call per entity with references to its components, with or without the entity first
TEST(Query, Each)
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::Entity;

    // Without entity: writes through the references are seen later with get
    {
        Swelter::World w;
        const Entity a = w.create(Position{ 1.f, 1.f }, Health{ 10.f });
        const Entity b = w.create(Position{ 2.f, 2.f }, Health{ 20.f });

        auto q = w.query<Position, const Health>();
        std::size_t calls{ 0 };
        q.each([&](Position& p, const Health& h) {
            p.x += h.h;
            ++calls;
            });
        CHECK(calls == 2);
        CHECK(w.get<Position>(a).x == 11.f && w.get<Position>(a).y == 1.f);
        CHECK(w.get<Position>(b).x == 22.f && w.get<Health>(b).h == 20.f);
    }

    // With entity: the references are the components of that entity, taken as Entity or const Entity&
    {
        Swelter::World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ static_cast<float>(100 + i) });
        }

        auto q = w.query<Position, const Health>();
        std::size_t calls{ 0 };
        q.each([&](Entity e, Position& p, const Health& h) {
            CHECK(&p == &w.get<Position>(e) && &h == &w.get<Health>(e));
            CHECK(h.h == p.x + 100.f);
            ++calls;
            });
        CHECK(calls == 10);

        calls = 0;
        q.each([&](const Entity& e, Position& p, const Health&) {
            CHECK(&p == &w.get<Position>(e));
            ++calls;
            });
        CHECK(calls == 10);
    }

    // The arguments follow the order of the query, also when it is the reverse of the IDs
    {
        Swelter::World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ static_cast<float>(100 + i) });
        }

        auto q_hp = w.query<Health, Position>();
        q_hp.each([&](Entity e, Health& h, Position& p) {
            CHECK(&h == &w.get<Health>(e) && &p == &w.get<Position>(e));
            CHECK(h.h == p.x + 100.f);
            });

        auto q_ph = w.query<Position, Health>();
        q_ph.each([&](Entity e, Position& p, Health& h) {
            CHECK(&h == &w.get<Health>(e) && &p == &w.get<Position>(e));
            });
    }

    // Reference types: T gives T&, const T gives const T&, and With adds no argument
    {
        Swelter::World w;
        w.create(Position{}, Health{}, TPlayer{});

        auto q = w.query<const Health, With<TPlayer>, Position>();
        std::size_t calls{ 0 };
        q.each([&](auto& h, auto& p) {
            static_assert(std::is_same_v<decltype(h), const Health&>);
            static_assert(std::is_same_v<decltype(p), Position&>);
            ++calls;
            });
        CHECK(calls == 1);

        // Must not compile: a const term can't be taken as a non-const reference
        // q.each([](Health&, Position&) {});
        // Must not compile: the entity can't be taken as a non-const reference
        // q.each([](Entity&, const Health&, Position&) {});
    }

    // Several archetypes and chunks: each matching entity once, the same entities as eachChunk
    {
        Swelter::World w;
        constexpr std::size_t N_PH = 3000;
        constexpr std::size_t N_PHT = 3000;
        constexpr std::size_t N_PHN = 500;
        constexpr std::size_t N_P = 1000;   // doesn't match: no Health

        std::vector<Entity> matching;
        for (std::size_t i{}; i < N_PH; ++i)  matching.push_back(w.create(Position{}, Health{ 1.f }));
        for (std::size_t i{}; i < N_PHT; ++i) matching.push_back(w.create(Position{}, Health{ 1.f }, TPlayer{}));
        for (std::size_t i{}; i < N_PHN; ++i) matching.push_back(w.create(Position{}, Health{ 1.f }, Name{ "n" }));
        for (std::size_t i{}; i < N_P; ++i)   w.create(Position{});

        auto q = w.query<Position, const Health>();

        std::vector<int> seen;
        q.each([&](Entity e, Position&, const Health& h) {
            if (e.index >= seen.size()) seen.resize(e.index + 1, 0);
            ++seen[e.index];
            CHECK(h.h == 1.f);
            });
        for (const Entity e : matching)
        {
            CHECK(e.index < seen.size() && seen[e.index] == 1);
        }

        // Same count as eachChunk and as each without entity
        std::size_t by_each{ 0 };
        std::size_t by_chunk{ 0 };
        q.each([&](Position&, const Health&) { ++by_each; });
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>, std::span<const Health>) { by_chunk += es.size(); });
        CHECK(by_each == N_PH + N_PHT + N_PHN && by_chunk == by_each);

        // With a Without
        std::size_t visited{ 0 };
        auto q_without = w.query<const Position, Without<TPlayer>>();
        q_without.each([&](const Position&) { ++visited; });
        CHECK(visited == N_PH + N_PHN + N_P);
    }

    // Only filters: the function takes only the entity, or nothing
    {
        Swelter::World w;
        const Entity a = w.create(Position{}, TPlayer{});
        const Entity b = w.create(Health{}, TPlayer{});
        w.create(Position{});

        auto q = w.query<With<TPlayer>>();
        std::size_t with_entity{ 0 };
        q.each([&](Entity e) {
            CHECK(e == a || e == b);
            ++with_entity;
            });
        CHECK(with_entity == 2);

        std::size_t without_entity{ 0 };
        q.each([&]() { ++without_entity; });
        CHECK(without_entity == 2);
    }

    // Empty archetypes are skipped, and a query created before the entities sees them
    {
        Swelter::World w;
        auto q = w.query<Position>();

        const Entity a = w.create(Position{}, Name{ "a" });
        w.create(Position{});
        w.destroy(a);

        std::size_t calls{ 0 };
        q.each([&](Position&) { ++calls; });
        CHECK(calls == 1);
    }


}

// Queries that must not compile. Uncomment one at a time to see the message.
[[maybe_unused]] static void queryTermsCompileErrors()
{
    Swelter::World w;
    // Swelter::Query<> q(w);
    // Swelter::Query<Position, Position> q(w); 
    // Swelter::Query<Position, const Position> q(w);
    // Swelter::Query<Position, Swelter::Without<Position>> q(w);
    // Swelter::Query<Position&> q(w);
    // Swelter::Query<TPlayer> q(w);
    // Swelter::Query<NonMove> q(w);
}

// Only used by Query.EdgeCases, so its ID is registered by the query itself
struct NeverUsed
{
    int v;
};

// Query: entities without components, With/Without of const types and Without of an unregistered component
TEST(Query, EdgeCases)
{
    using Swelter::With;
    using Swelter::Without;
    using Swelter::Entity;

    // Entities without components live in the root, and a query with only Without visits them
    {
        Swelter::World w;
        const Entity a = w.create();
        const Entity b = w.create();
        w.create(Name{ "n" });
        w.create(Position{});

        auto q = w.query<Without<Name>>();
        std::size_t visited{ 0 };
        std::size_t roots{ 0 };
        q.each([&](Entity e) {
            ++visited;
            if (e == a || e == b) ++roots;
            });
        // a, b and the one with Position
        CHECK(visited == 3 && roots == 2);

        // The root is skipped once it is empty
        w.destroy(a);
        w.destroy(b);
        visited = 0;
        q.each([&](Entity) { ++visited; });
        CHECK(visited == 1);
    }

    // With<const T> and Without<const T> match the same archetypes as With<T> and Without<T>
    {
        Swelter::World w;
        w.create(Position{}, TPlayer{});
        w.create(Position{}, Health{});
        w.create(Position{});

        auto count = [](auto& q) {
            std::size_t n{ 0 };
            q.each([&](const Position&) { ++n; });
            return n;
            };

        auto q_with = w.query<const Position, With<TPlayer>>();
        auto q_with_c = w.query<const Position, With<const TPlayer>>();
        auto q_without = w.query<const Position, Without<Health>>();
        auto q_without_c = w.query<const Position, Without<const Health>>();
        CHECK(count(q_with) == 1 && count(q_with_c) == 1);
        CHECK(count(q_without) == 2 && count(q_without_c) == 2);
        CHECK(q_with.debugMatchedCount() == q_with_c.debugMatchedCount());
        CHECK(q_without.debugMatchedCount() == q_without_c.debugMatchedCount());
    }

    // Without of a component nobody has used: the query registers it and matches everything else
    {
        Swelter::World w;
        w.create(Position{});
        w.create(Position{}, Health{});

        const std::size_t registered = Swelter::CmpRegistry::count();
        auto q = w.query<Position, Without<NeverUsed>>();
        CHECK(Swelter::CmpRegistry::count() == registered + 1);

        std::size_t visited{ 0 };
        q.each([&](Position&) { ++visited; });
        CHECK(visited == 2);

        // And an entity that does have it is excluded from then on
        w.create(Position{}, NeverUsed{ 1 });
        visited = 0;
        q.each([&](Position&) { ++visited; });
        CHECK(visited == 2);

        // A query that requires it only sees that one
        auto q_req = w.query<const NeverUsed>();
        std::size_t req{ 0 };
        q_req.each([&](const NeverUsed& n) { CHECK(n.v == 1); ++req; });
        CHECK(req == 1);
    }
}


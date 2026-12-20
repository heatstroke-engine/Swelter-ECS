/**
 * @file test_world.cpp
 * @brief Tests of the World: archetype graph, create, destroy, add, remove and bundles.
 */

#include "common.hpp"

#include <thread>

// World: archetype lookup and graph edges (needs the debug-only accessors)
TEST(World, Graph)
{
    using Swelter::CmpRegistry;

    Swelter::World w;
    const Swelter::ArchetypeId_t root = 0;
    const Swelter::CmpId_t pos = CmpRegistry::id<Position>();
    const Swelter::CmpId_t hp = CmpRegistry::id<Health>();
    const Swelter::CmpId_t tag = CmpRegistry::id<TPlayer>();

    // A new world only has the root archetype: no components
    CHECK(w.debugArchetypeCount() == 1);
    CHECK(w.debugArchetype(root).ids.empty());

    // Cold path: the same list gives the same archetype, a different one creates a new archetype
    std::vector<Swelter::CmpId_t> pos_hp_ids = { pos, hp };
    std::ranges::sort(pos_hp_ids);
    const Swelter::ArchetypeId_t pos_hp = w.debugFindOrCreateArchetype(pos_hp_ids);
    CHECK(w.debugFindOrCreateArchetype(pos_hp_ids) == pos_hp);
    CHECK(w.debugArchetypeCount() == 2);
    CHECK(w.debugFindOrCreateArchetype({}) == root);

    // root + Position: the first time creates the archetype and the edge
    const Swelter::ArchetypeId_t only_pos = w.debugArchetypeWith(root, pos);
    CHECK(w.debugArchetypeCount() == 3);
    CHECK(w.debugArchetype(only_pos).ids == std::vector<Swelter::CmpId_t>{pos});
    CHECK(w.debugArchetype(root).add_edges.size() == 1);

    // The second time follows the edge: no new archetype and no new edge
    CHECK(w.debugArchetypeWith(root, pos) == only_pos);
    CHECK(w.debugArchetypeCount() == 3);
    CHECK(w.debugArchetype(root).add_edges.size() == 1);

    // The inverse edge was stored too: removing Position goes back to the root without creating anything
    CHECK(w.debugArchetype(only_pos).remove_edges.size() == 1);
    CHECK(w.debugArchetypeWithout(only_pos, pos) == root);
    CHECK(w.debugArchetypeCount() == 3);

    // The order components are added in doesn't matter: {Position} + Health == {Health} + Position
    CHECK(w.debugArchetypeWith(only_pos, hp) == pos_hp);
    CHECK(w.debugArchetypeCount() == 3);                              // pos_hp already existed
    const Swelter::ArchetypeId_t only_hp = w.debugArchetypeWith(root, hp);
    CHECK(w.debugArchetypeCount() == 4);
    CHECK(w.debugArchetypeWith(only_hp, pos) == pos_hp);
    CHECK(w.debugArchetypeCount() == 4);

    // Removing walks back through the inverse edges created above
    CHECK(w.debugArchetypeWithout(pos_hp, hp) == only_pos);
    CHECK(w.debugArchetypeWithout(pos_hp, pos) == only_hp);
    CHECK(w.debugArchetypeCount() == 4);

    // Adding a component it already has, or removing one it doesn't have: same archetype, no edges stored
    const std::size_t pos_hp_add_edges = w.debugArchetype(pos_hp).add_edges.size();
    CHECK(w.debugArchetypeWith(pos_hp, pos) == pos_hp);
    CHECK(w.debugArchetype(pos_hp).add_edges.size() == pos_hp_add_edges);
    const std::size_t root_remove_edges = w.debugArchetype(root).remove_edges.size();
    CHECK(w.debugArchetypeWithout(root, pos) == root);
    CHECK(w.debugArchetype(root).remove_edges.size() == root_remove_edges);

    // A tag is part of the identity: {Position} and {Position, TPlayer} are different archetypes
    const Swelter::ArchetypeId_t pos_tag = w.debugArchetypeWith(only_pos, tag);
    CHECK(pos_tag != only_pos);
    CHECK(w.debugArchetype(pos_tag).bitset.test(tag));
    CHECK(w.debugArchetypeWithout(pos_tag, tag) == only_pos);
}

// World: create, get and has
TEST(World, Create)
{
    Swelter::World w;

    // rvalues
    const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Health{ 3.f });
    CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
    CHECK(w.get<Health>(e).h == 3.f);
    CHECK(w.has<Position>(e) && w.has<Health>(e));
    CHECK(!w.has<Name>(e) && !w.has<TPlayer>(e));

    // get returns a reference into the chunk: writing through it changes the stored value
    w.get<Health>(e).h = 10.f;
    CHECK(w.get<Health>(e).h == 10.f);

    // const get
    const Swelter::World& cw = w;
    CHECK(cw.get<Position>(e).y == 2.f);

    // lvalues and const lvalues are copied, the originals are untouched
    Position p{ 5.f, 6.f };
    const Health h{ 7.f };
    const Swelter::Entity e_lvalue = w.create(p, h);
    CHECK(w.get<Position>(e_lvalue).x == 5.f && w.get<Health>(e_lvalue).h == 7.f);
    w.get<Position>(e_lvalue).x = -1.f;
    CHECK(p.x == 5.f);

    // Non trivial component
    const Swelter::Entity e_name = w.create(Name{ longName(1) });
    CHECK(w.get<Name>(e_name).s == longName(1));

    // Tags have no data, but has() sees them
    const Swelter::Entity e_tag = w.create(Position{}, TPlayer{});
    CHECK(w.has<TPlayer>(e_tag) && w.has<Position>(e_tag));

    // No components: the entity lives in the root archetype
    const Swelter::Entity e_empty = w.create();
    CHECK(!w.has<Position>(e_empty));

    // Different entities get different ids
    CHECK(e != e_lvalue && e_lvalue != e_name);

    // The order of the arguments doesn't matter: same archetype
    const Swelter::Entity e_swapped = w.create(Health{ 1.f }, Position{ 2.f, 3.f });
    CHECK(w.debugArchetypeOf(e_swapped) == w.debugArchetypeOf(e));
    CHECK(w.debugArchetypeOf(e_lvalue) == w.debugArchetypeOf(e));
    CHECK(w.get<Position>(e_swapped).y == 3.f);

    CHECK(w.debugArchetypeOf(e_tag) != w.debugArchetypeOf(e));
    CHECK(w.debugArchetypeOf(e_empty) == 0);
}

// World: destroy
TEST(World, Destroy)
{
    const int alive_before = Tracked::alive;
    {
        Swelter::World w;

        // Only the components stored in the world count: the temporaries passed to create are already destroyed
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }
        CHECK(Tracked::alive == alive_before + 3);

        CHECK(w.valid(es[0]) && w.valid(es[1]) && w.valid(es[2]));
        CHECK(!w.valid(Swelter::NULL_ENTITY));

        // Destroy the first one: the last row (es[2]) fills its hole and the table follows it
        w.destroy(es[0]);
        CHECK(!w.valid(es[0]));
        CHECK(w.valid(es[1]) && w.valid(es[2]));
        CHECK(Tracked::alive == alive_before + 2);
        CHECK(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        CHECK(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        // Destroy the last row: nothing moves
        w.destroy(es[2]);
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Tracked>(es[1]).value == 1);

        // The released index is reused (LIFO) with the next generation
        const Swelter::Entity reused = w.create(Position{}, Tracked{ 9 });
        CHECK(reused.index == es[2].index && reused.generation == es[2].generation + 1);
        CHECK(w.valid(reused) && !w.valid(es[2]));     // same index, only the new handle is valid
        CHECK(w.get<Tracked>(reused).value == 9);
        CHECK(Tracked::alive == alive_before + 2);

        // Entity without components (root archetype)
        const Swelter::Entity empty = w.create();
        CHECK(w.valid(empty));
        w.destroy(empty);
        CHECK(!w.valid(empty));
    }
    // The world destructor destroys the components still alive
    CHECK(Tracked::alive == alive_before);

    // Many entities over several chunks: every live entity keeps its own components
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        const std::size_t count = 3000;     // a few chunks of {Position, Name}
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Name{ longName(i) }));
        }

        // Every third entity: holes in every chunk, filled with rows from the last one
        std::vector<bool> alive(count, true);
        for (std::size_t i{}; i < count; i += 3)
        {
            w.destroy(es[i]);
            alive[i] = false;
        }

        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.valid(es[i]) == alive[i]);
            if (!alive[i]) continue;
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
        }
    }

    // Destroying a dead entity stops the program in debug (SWELTER_RUN_TIME_ASSERT), so it is not tested here
}

// World: add and remove (moving an entity between archetypes)
TEST(World, AddRemove)
{
    // Values survive every move, in both directions
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f });

        // rvalue
        w.add(e, Health{ 3.f });
        CHECK(w.has<Position>(e) && w.has<Health>(e));
        CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        CHECK(w.get<Health>(e).h == 3.f);

        // lvalue: copied, the original keeps its value
        Name name{ longName(1) };
        w.add(e, name);
        CHECK(name.s == longName(1));
        CHECK(w.get<Name>(e).s == longName(1));
        CHECK(w.get<Position>(e).y == 2.f && w.get<Health>(e).h == 3.f);

        // Remove them one by one, down to the root archetype
        w.remove<Health>(e);
        CHECK(!w.has<Health>(e));
        CHECK(w.get<Position>(e).x == 1.f && w.get<Name>(e).s == longName(1));

        w.remove<Name>(e);
        CHECK(!w.has<Name>(e) && w.get<Position>(e).y == 2.f);

        w.remove<Position>(e);
        CHECK(!w.has<Position>(e));
        CHECK(w.debugArchetypeOf(e) == 0);

        // From the root archetype, with a const lvalue
        const Health h{ 8.f };
        w.add(e, h);
        CHECK(w.get<Health>(e).h == 8.f);
    }

    // Live instances: a move creates and destroys nothing beyond the component added or removed
    const int alive_before = Tracked::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Tracked{ 7 });
        CHECK(Tracked::alive == alive_before + 1);

        // Only Tracked is removed. Together with the next block, both orders of the IDs are covered
        w.remove<Tracked>(e);
        CHECK(Tracked::alive == alive_before);
        CHECK(w.get<Position>(e).x == 1.f);

        w.add(e, Tracked{ 8 });
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Tracked>(e).value == 8 && w.get<Position>(e).y == 2.f);

        // Tracked is moved, not removed
        w.remove<Position>(e);
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Tracked>(e).value == 8);

        w.add(e, Health{ 1.f });
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Tracked>(e).value == 8);

        // Last component of the destination list: the rest of the source must still be destroyed
        const Swelter::Entity only = w.create(Tracked{ 9 });
        CHECK(Tracked::alive == alive_before + 2);
        w.remove<Tracked>(only);
        CHECK(Tracked::alive == alive_before + 1);
    }
    // The world destructor destroys what was left, at its new location
    CHECK(Tracked::alive == alive_before);

    // Adding a component it already has overwrites the value without moving the entity
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Tracked{ 1 }, Position{});
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
        const std::size_t arch_count = w.debugArchetypeCount();
        w.add(e, Tracked{ 2 });
        CHECK(w.get<Tracked>(e).value == 2);
        CHECK(Tracked::alive == alive_before + 1);

        Tracked lvalue{ 3 };
        w.add(e, lvalue);
        CHECK(w.get<Tracked>(e).value == 3 && lvalue.value == 3);
        CHECK(w.debugArchetypeOf(e) == arch);
        CHECK(w.debugArchetypeCount() == arch_count);

        // Removing a component it doesn't have changes nothing
        w.remove<Health>(e);
        CHECK(w.get<Tracked>(e).value == 3);
        CHECK(w.debugArchetypeOf(e) == arch);
    }
    CHECK(Tracked::alive == alive_before);

    // The last row of the source archetype fills the hole and the table follows it
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }

        w.remove<Position>(es[0]);
        CHECK(w.get<Tracked>(es[0]).value == 0);
        CHECK(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        CHECK(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        // Now es[2] is at row 0 and es[1] is the last row: moving the last row moves nothing else
        w.remove<Position>(es[1]);
        CHECK(w.get<Tracked>(es[1]).value == 1);
        CHECK(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        CHECK(Tracked::alive == alive_before + 3);

        // destroy still finds a moved entity
        w.destroy(es[0]);
        CHECK(Tracked::alive == alive_before + 2);
        CHECK(w.get<Tracked>(es[1]).value == 1);
    }
    CHECK(Tracked::alive == alive_before);

    // Tags have no column, but they change the archetype
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 4.f, 5.f });
        const Swelter::ArchetypeId_t no_tag = w.debugArchetypeOf(e);
        w.add(e, TPlayer{});
        CHECK(w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);
        const Swelter::ArchetypeId_t with_tag = w.debugArchetypeOf(e);
        CHECK(with_tag != no_tag);

        // Adding it again does nothing
        w.add(e, TPlayer{});
        CHECK(w.debugArchetypeOf(e) == with_tag);

        // The tag is kept while another component is removed and added
        w.remove<Position>(e);
        CHECK(w.has<TPlayer>(e) && !w.has<Position>(e));
        w.add(e, Position{ 6.f, 7.f });
        CHECK(w.has<TPlayer>(e) && w.get<Position>(e).y == 7.f);

        w.remove<TPlayer>(e);
        CHECK(!w.has<TPlayer>(e) && w.get<Position>(e).x == 6.f);
        CHECK(w.debugArchetypeOf(e) == no_tag);

        // Only a tag left: removing it goes back to the root
        const Swelter::Entity only_tag = w.create(TPlayer{});
        w.remove<TPlayer>(only_tag);
        CHECK(!w.has<TPlayer>(only_tag));
    }

    // Going and coming back follows the edges: no new archetypes
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{});
        const Swelter::ArchetypeId_t start = w.debugArchetypeOf(e);

        w.add(e, Health{ 1.f });
        const std::size_t arch_count = w.debugArchetypeCount();

        w.remove<Health>(e);
        CHECK(w.debugArchetypeOf(e) == start);
        w.add(e, Health{ 2.f });
        w.remove<Health>(e);
        CHECK(w.debugArchetypeOf(e) == start);
        CHECK(w.debugArchetypeCount() == arch_count);
    }

    // Many entities over several chunks, moved there and back
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        const std::size_t count = 3000;
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Name{ longName(i) }));
        }

        // Every other entity gets a Health: holes in the source, rows appended to the destination
        for (std::size_t i{}; i < count; i += 2)
        {
            w.add(es[i], Health{ static_cast<float>(i) });
        }
        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
            CHECK(w.has<Health>(es[i]) == (i % 2 == 0));
        }

        for (std::size_t i{}; i < count; i += 2)
        {
            CHECK(w.get<Health>(es[i]).h == static_cast<float>(i));
            w.remove<Health>(es[i]);
        }
        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(!w.has<Health>(es[i]));
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
        }
    }
}

// Bundles: registry and archetype graph edges
TEST(World, BundleGraph)
{
    using Swelter::BundleRegistry;
    using Swelter::CmpId_t;
    using Swelter::CmpRegistry;

    const CmpId_t pos = CmpRegistry::id<Position>();
    const CmpId_t hp = CmpRegistry::id<Health>();
    const CmpId_t name = CmpRegistry::id<Name>();
    const CmpId_t tag = CmpRegistry::id<TPlayer>();
    auto sorted = [](std::vector<CmpId_t> v) { std::ranges::sort(v); return v; };

    // Registry: the id is stable and the stored ids are sorted, whatever the order of the types
    const Swelter::BundleId_t b_ph = BundleRegistry::id<Position, Health>();
    CHECK((BundleRegistry::id<Position, Health>() == b_ph));
    CHECK(BundleRegistry::ids(b_ph) == sorted({ pos, hp }));
    CHECK((BundleRegistry::ids(BundleRegistry::id<Health, Position>()) == sorted({ pos, hp })));
    const Swelter::BundleId_t b_hn = BundleRegistry::id<Health, Name>();
    CHECK(b_hn != b_ph);
    const Swelter::BundleId_t b_pt = BundleRegistry::id<Position, TPlayer>();
    CHECK(BundleRegistry::ids(b_pt) == sorted({ pos, tag }));
    const Swelter::BundleId_t b_empty = BundleRegistry::id<>();
    CHECK(BundleRegistry::ids(b_empty).empty());

    Swelter::World w;
    const Swelter::ArchetypeId_t root = 0;

    // root + {Position, Health}: one archetype, one bundle edge and nothing else
    const Swelter::ArchetypeId_t pos_hp = w.debugArchetypeWithBundle(root, b_ph);
    CHECK(w.debugArchetypeCount() == 2);
    CHECK(w.debugArchetype(pos_hp).ids == sorted({ pos, hp }));
    CHECK(w.debugArchetype(root).bundle_add_edges.size() == 1);
    CHECK(w.debugArchetype(root).add_edges.empty());               // component edges are untouched
    CHECK(w.debugArchetype(pos_hp).bundle_remove_edges.empty());   // no inverse edge
    CHECK(w.debugArchetype(pos_hp).remove_edges.empty());

    // The second time follows the edge
    CHECK(w.debugArchetypeWithBundle(root, b_ph) == pos_hp);
    CHECK(w.debugArchetypeCount() == 2);
    CHECK(w.debugArchetype(root).bundle_add_edges.size() == 1);

    // Same archetype as adding the components one by one
    const Swelter::ArchetypeId_t only_pos = w.debugArchetypeWith(root, pos);
    CHECK(w.debugArchetypeWith(only_pos, hp) == pos_hp);
    CHECK(w.debugArchetypeCount() == 3);

    // Several components in a single jump: no intermediate archetypes ({Position, Name} is never created)
    const Swelter::ArchetypeId_t pos_hp_name = w.debugArchetypeWithBundle(only_pos, b_hn);
    CHECK(w.debugArchetypeCount() == 4);
    CHECK(w.debugArchetype(pos_hp_name).ids == sorted({ pos, hp, name }));

    // Overlap: {Position} + {Position, Health} == {Position, Health}
    CHECK(w.debugArchetypeWithBundle(only_pos, b_ph) == pos_hp);
    CHECK(w.debugArchetypeCount() == 4);

    // It already has the whole bundle: same archetype
    CHECK(w.debugArchetypeWithBundle(pos_hp, b_ph) == pos_hp);
    CHECK(w.debugArchetypeCount() == 4);

    // Empty bundle: same archetype
    CHECK(w.debugArchetypeWithBundle(pos_hp, b_empty) == pos_hp);
    CHECK(w.debugArchetypeCount() == 4);

    // Removing a bundle
    const std::size_t pos_hp_name_remove_edges = w.debugArchetype(pos_hp_name).remove_edges.size();
    const Swelter::ArchetypeId_t only_name = w.debugArchetypeWithoutBundle(pos_hp_name, b_ph);
    CHECK(w.debugArchetype(only_name).ids == std::vector<CmpId_t>{name});
    CHECK(w.debugArchetypeCount() == 5);
    CHECK(w.debugArchetype(pos_hp_name).bundle_remove_edges.size() == 1);
    CHECK(w.debugArchetype(pos_hp_name).remove_edges.size() == pos_hp_name_remove_edges);
    CHECK(w.debugArchetypeWithoutBundle(pos_hp_name, b_ph) == only_name);
    CHECK(w.debugArchetype(pos_hp_name).bundle_remove_edges.size() == 1);

    // Only part of the bundle is present: the missing components are ignored
    CHECK(w.debugArchetypeWithoutBundle(only_pos, b_ph) == root);
    CHECK(w.debugArchetypeWithoutBundle(only_name, b_ph) == only_name);

    // None of them is present
    CHECK(w.debugArchetypeWithoutBundle(root, b_ph) == root);
    CHECK(w.debugArchetypeCount() == 5);

    // Why there is no inverse edge: {Position} + {Position, Health} lands in pos_hp,
    // but removing {Position, Health} from there goes to the root, not back to {Position}
    CHECK(w.debugArchetypeWithoutBundle(pos_hp, b_ph) == root);

    // A tag in a bundle is part of the identity
    const Swelter::ArchetypeId_t pos_tag = w.debugArchetypeWithBundle(root, b_pt);
    CHECK(pos_tag != only_pos);
    CHECK(w.debugArchetype(pos_tag).bitset.test(tag) && w.debugArchetype(pos_tag).bitset.test(pos));
    CHECK(w.debugArchetypeWithoutBundle(pos_tag, b_pt) == root);
}

// Bundles: an add edge keeps the column of each component of the bundle, in the order of its types
TEST(World, BundleEdgeColumns)
{
    using Swelter::BundleRegistry;
    using Swelter::CmpId_t;
    using Swelter::CmpRegistry;

    const CmpId_t pos = CmpRegistry::id<Position>();
    const CmpId_t hp = CmpRegistry::id<Health>();
    const CmpId_t name = CmpRegistry::id<Name>();

    // declaredIds keeps the order of the types; ids is sorted
    const Swelter::BundleId_t b_hp_pos = BundleRegistry::id<Health, Position>();
    CHECK((BundleRegistry::declaredIds(b_hp_pos) == std::vector<CmpId_t>{ hp, pos }));
    const Swelter::BundleId_t b_pos_hp = BundleRegistry::id<Position, Health>();
    CHECK((BundleRegistry::declaredIds(b_pos_hp) == std::vector<CmpId_t>{ pos, hp }));

    Swelter::World w;
    const Swelter::ArchetypeId_t root = 0;

    // Each column is the one of that component in the destination, whatever the order of the types
    auto checkColumns = [&w](Swelter::ArchetypeId_t src, Swelter::BundleId_t b) {
        const Swelter::ArchetypeId_t dst = w.debugArchetypeWithBundle(src, b);
        const auto& edges = w.debugArchetype(src).bundle_add_edges;
        const auto it = std::ranges::find_if(edges, [b](const Swelter::BundleEdge& e){ return e.id == b; });
        CHECK(it != edges.end());
        if(it == edges.end()) { return; }
        CHECK(it->target == dst);
        const std::vector<CmpId_t>& declared = BundleRegistry::declaredIds(b);
        CHECK(it->columns.size() == declared.size());
        CHECK(it->in_source.size() == declared.size());
        for(std::size_t k{}; k < declared.size() && k < it->columns.size() && k < it->in_source.size(); ++k)
        {
            CHECK(it->columns[k] == w.debugArchetype(dst).cmpIdToColumnId(declared[k]));
            CHECK((it->in_source[k] != 0) == w.debugArchetype(src).bitset.test(declared[k]));
        }
    };
    checkColumns(root, b_hp_pos);
    checkColumns(root, b_pos_hp);

    // From a non-root archetype the destination has more columns than the bundle
    const Swelter::ArchetypeId_t only_name = w.debugArchetypeWith(root, name);
    checkColumns(only_name, b_hp_pos);

    // Overlap: from {Position} the bundle <Health, Position> has Position in the source and Health not
    const Swelter::ArchetypeId_t only_pos = w.debugArchetypeWith(root, pos);
    checkColumns(only_pos, b_hp_pos);

    // The source already has the whole bundle: every component is in the source
    const Swelter::ArchetypeId_t all = w.debugArchetypeWithBundle(only_name, b_hp_pos);
    checkColumns(all, b_pos_hp);

    // Remove edges don't keep columns nor in_source
    w.debugArchetypeWithoutBundle(all, b_pos_hp);
    for(const Swelter::BundleEdge& e : w.debugArchetype(all).bundle_remove_edges)
    {
        CHECK(e.columns.empty());
        CHECK(e.in_source.empty());
    }

    // The values land in their columns whatever the order of the arguments
    const Swelter::Entity a = w.create(Health{7.F}, Position{1.F, 2.F});
    const Swelter::Entity b = w.create(Position{3.F, 4.F}, Health{8.F});
    CHECK(w.get<Health>(a).h == 7.F);
    CHECK(w.get<Position>(a).x == 1.F && w.get<Position>(a).y == 2.F);
    CHECK(w.get<Health>(b).h == 8.F);
    CHECK(w.get<Position>(b).x == 3.F && w.get<Position>(b).y == 4.F);

    // add: with a move, and without one (overwriting)
    const Swelter::Entity c = w.create(Name{"c"});
    w.add(c, Health{9.F}, Position{5.F, 6.F});
    CHECK(w.get<Health>(c).h == 9.F);
    CHECK(w.get<Position>(c).x == 5.F);
    CHECK(w.get<Name>(c).s == "c");
    w.add(c, Position{7.F, 8.F}, Health{10.F});
    CHECK(w.get<Health>(c).h == 10.F);
    CHECK(w.get<Position>(c).y == 8.F);

    // add with overlap: Name is overwritten (it was in the source) and Health is constructed
    const Swelter::Entity d = w.create(Name{"old"});
    w.add(d, Health{11.F}, Name{"new"});
    CHECK(w.get<Health>(d).h == 11.F);
    CHECK(w.get<Name>(d).s == "new");
}

// Bundles: references and cv-qualifiers don't create new bundles
TEST(World, BundleRegistryCvref)
{
    using Swelter::BundleRegistry;

    CHECK((BundleRegistry::id<const Position&, Health&&>() == BundleRegistry::id<Position, Health>()));
    CHECK(BundleRegistry::id<const Name>() == BundleRegistry::id<Name>());
}

// World: create, add and remove with several components (bundles)
TEST(World, Bundles)
{
    // create: the order of the types doesn't matter, and the second time only follows the edge
    {
        Swelter::World w;
        const Swelter::Entity a = w.create(Position{}, Health{});
        const std::size_t arch_count = w.debugArchetypeCount();
        const std::size_t root_edges = w.debugArchetype(0).bundle_add_edges.size();

        const Swelter::Entity b = w.create(Position{}, Health{});
        CHECK(w.debugArchetypeOf(b) == w.debugArchetypeOf(a));
        CHECK(w.debugArchetypeCount() == arch_count);
        CHECK(w.debugArchetype(0).bundle_add_edges.size() == root_edges);

        // <Health, Position> is another bundle (one more edge), but the same archetype
        const Swelter::Entity c = w.create(Health{}, Position{});
        CHECK(w.debugArchetypeOf(c) == w.debugArchetypeOf(a));
        CHECK(w.debugArchetypeCount() == arch_count);
    }

    // add with several components: one move, no intermediate archetypes
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f });
        const std::size_t arch_count = w.debugArchetypeCount();
        const Name name{ longName(1) };
        w.add(e, Health{ 3.f }, name);                // rvalue and const lvalue
        CHECK(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        CHECK(w.get<Health>(e).h == 3.f);
        CHECK(w.get<Name>(e).s == longName(1) && name.s == longName(1));
        CHECK(w.debugArchetypeCount() == arch_count + 1);   // only {Position, Health, Name}
    }

    const int alive_before = Tracked::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 4.f, 5.f }, Tracked{ 1 });
        CHECK(Tracked::alive == alive_before + 1);

        // Overlap: Tracked is already there (overwritten), Health is new (constructed)
        w.add(e, Tracked{ 5 }, Health{ 2.f });
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.get<Tracked>(e).value == 5 && w.get<Health>(e).h == 2.f);
        CHECK(w.get<Position>(e).x == 4.f);

        // It already has all of them: no move, values overwritten
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
        w.add(e, Health{ 7.f }, Tracked{ 6 });
        CHECK(w.get<Tracked>(e).value == 6 && w.get<Health>(e).h == 7.f);
        CHECK(Tracked::alive == alive_before + 1);
        CHECK(w.debugArchetypeOf(e) == arch);

        // Tags in a bundle: a new one changes the archetype, one it already has doesn't
        w.add(e, TPlayer{}, Name{ longName(2) });
        CHECK(w.has<TPlayer>(e) && w.get<Name>(e).s == longName(2));
        const Swelter::ArchetypeId_t with_tag = w.debugArchetypeOf(e);
        w.add(e, TPlayer{}, Health{ 9.f });
        CHECK(w.get<Health>(e).h == 9.f);
        CHECK(w.debugArchetypeOf(e) == with_tag);

        // Now e has {Position, Health, Name, Tracked, TPlayer}
        w.remove<Health, Name>(e);
        CHECK(!w.has<Health>(e) && !w.has<Name>(e));
        CHECK(w.get<Position>(e).y == 5.f && w.get<Tracked>(e).value == 6 && w.has<TPlayer>(e));
        CHECK(Tracked::alive == alive_before + 1);

        // Only part of the bundle is present: Health is ignored, Tracked is destroyed
        w.remove<Health, Tracked>(e);
        CHECK(!w.has<Tracked>(e));
        CHECK(Tracked::alive == alive_before);
        CHECK(w.get<Position>(e).x == 4.f);

        // None of them is present: nothing changes
        const Swelter::ArchetypeId_t before = w.debugArchetypeOf(e);
        w.remove<Health, Name>(e);
        CHECK(w.debugArchetypeOf(e) == before);

        // Removing everything goes back to the root
        w.remove<TPlayer, Position>(e);
        CHECK(!w.has<Position>(e) && !w.has<TPlayer>(e));
        CHECK(w.debugArchetypeOf(e) == 0);

        // And from the root, a whole bundle at once
        w.add(e, Tracked{ 3 }, Position{ 8.f, 8.f });
        CHECK(w.get<Tracked>(e).value == 3 && w.get<Position>(e).x == 8.f);
        CHECK(Tracked::alive == alive_before + 1);
    }
    CHECK(Tracked::alive == alive_before);

    // The last row of the source fills the hole left by a bundle move
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }

        w.add(es[0], Health{ 10.f }, Name{ longName(10) });
        CHECK(w.get<Tracked>(es[0]).value == 0 && w.get<Name>(es[0]).s == longName(10));
        CHECK(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        CHECK(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        w.remove<Position, Tracked>(es[2]);
        CHECK(w.get<Tracked>(es[1]).value == 1);
        CHECK(Tracked::alive == alive_before + 2);
    }
    CHECK(Tracked::alive == alive_before);

    // Many entities over several chunks, there and back with a bundle
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        const std::size_t count = 3000;
        for (std::size_t i{}; i < count; ++i)
        {
            es.push_back(w.create(Name{ longName(i) }, Position{ static_cast<float>(i), 0.f }));
        }

        for (std::size_t i{}; i < count; i += 3)
        {
            w.add(es[i], Health{ static_cast<float>(i) }, Tracked{ static_cast<int>(i) });
        }
        CHECK(Tracked::alive == alive_before + static_cast<int>((count + 2) / 3));
        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
            CHECK(w.has<Tracked>(es[i]) == (i % 3 == 0));
            if (i % 3 == 0)
            {
                CHECK(w.get<Tracked>(es[i]).value == static_cast<int>(i));
                CHECK(w.get<Health>(es[i]).h == static_cast<float>(i));
            }
        }

        for (std::size_t i{}; i < count; i += 3)
        {
            w.remove<Tracked, Health>(es[i]);
        }
        CHECK(Tracked::alive == alive_before);
        for (std::size_t i{}; i < count; ++i)
        {
            CHECK(!w.has<Health>(es[i]));
            CHECK(w.get<Position>(es[i]).x == static_cast<float>(i));
            CHECK(w.get<Name>(es[i]).s == longName(i));
        }
    }
}

// World: add overwrites components that can't be assigned by rebuilding them in place
TEST(World, AddNonAssignable)
{
    static_assert(Swelter::Component<Fixed>);
    static_assert(!std::is_copy_assignable_v<Fixed> && !std::is_move_assignable_v<Fixed>);

    const int alive_before = Fixed::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Fixed{ 1 });
        CHECK(Fixed::alive == alive_before + 1);
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);

        // rvalue: rebuilt with the new value, without moving the entity
        w.add(e, Fixed{ 2 });
        CHECK(w.get<Fixed>(e).value == 2);
        CHECK(Fixed::alive == alive_before + 1);
        CHECK(w.debugArchetypeOf(e) == arch);

        // lvalue: copied, the original is untouched
        const Fixed f{ 3 };
        w.add(e, f);
        CHECK(w.get<Fixed>(e).value == 3 && f.value == 3);
        CHECK(Fixed::alive == alive_before + 2);

        // Overlapping bundle: Fixed is rebuilt, Health is constructed, Position keeps its value
        w.add(e, Fixed{ 4 }, Health{ 5.f });
        CHECK(w.get<Fixed>(e).value == 4 && w.get<Health>(e).h == 5.f);
        CHECK(w.get<Position>(e).x == 1.f);
        CHECK(Fixed::alive == alive_before + 2);

        // A new Fixed in an entity without it is just constructed
        const Swelter::Entity other = w.create(Position{});
        w.add(other, Fixed{ 6 });
        CHECK(w.get<Fixed>(other).value == 6);
        CHECK(Fixed::alive == alive_before + 3);

        // Moving between archetypes still works with a non assignable type
        w.remove<Position>(e);
        CHECK(w.get<Fixed>(e).value == 4);
        CHECK(Fixed::alive == alive_before + 3);
    }
    // The world destructor destroys the components still alive, and f is out of scope
    CHECK(Fixed::alive == alive_before);
}


// Each World has its own ChunkPool (#43): several Worlds can change their entities at the same time
// from different threads. Each thread creates and destroys enough entities to take and return many
// chunks, in several rounds, so the pools reuse their free chunks. With a single global pool,
// ThreadSanitizer reports a data race in its free list.
TEST(World, SeparateWorldsInParallel)
{
    constexpr std::size_t WORLDS = 4;
    constexpr std::size_t ROUNDS = 3;
    constexpr std::size_t ENTITIES = 5000;     // About 6 chunks of Position + Health per World

    // The checks run on the main thread, after the join: CHECK isn't meant to be called from other threads
    std::array<std::size_t, WORLDS> wrong_values{};
    std::array<std::size_t, WORLDS> wrong_alive{};

    auto work = [&](std::size_t t)
    {
        Swelter::World w;
        const float tag = static_cast<float>(t);

        for (std::size_t round{}; round < ROUNDS; ++round)
        {
            std::vector<Swelter::Entity> es;
            es.reserve(ENTITIES);
            for (std::size_t i{}; i < ENTITIES; ++i)
            {
                es.push_back(w.create(Position{ static_cast<float>(i), tag }, Health{ static_cast<float>(round) }));
            }

            // Destroy the even ones: rows move to fill the holes and the last chunks go back to the pool
            for (std::size_t i{}; i < ENTITIES; i += 2)
            {
                w.destroy(es[i]);
            }

            // The odd ones keep their values, which belong to this World and this round
            for (std::size_t i{ 1 }; i < ENTITIES; i += 2)
            {
                if (!w.valid(es[i]))
                {
                    ++wrong_alive[t];
                    continue;
                }
                const Position& p = w.get<Position>(es[i]);
                if (p.x != static_cast<float>(i) || p.y != tag || w.get<Health>(es[i]).h != static_cast<float>(round))
                {
                    ++wrong_values[t];
                }
            }

            // Destroy the rest: every chunk goes back to the pool, and the next round takes them again
            for (std::size_t i{ 1 }; i < ENTITIES; i += 2)
            {
                w.destroy(es[i]);
            }
            for (const Swelter::Entity e : es)
            {
                if (w.valid(e))
                {
                    ++wrong_alive[t];
                }
            }
        }
    };

    std::array<std::thread, WORLDS> threads;
    for (std::size_t t{}; t < WORLDS; ++t)
    {
        threads[t] = std::thread(work, t);
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    for (std::size_t t{}; t < WORLDS; ++t)
    {
        CHECK(wrong_values[t] == 0, "An entity has values of another World or another round");
        CHECK(wrong_alive[t] == 0, "An entity is alive when it shouldn't, or the other way round");
    }
}

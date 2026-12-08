#include <iostream>

#include <swelter.hpp>
#include <log.hpp>
#include <format>
#include <array>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <cstring>
#include <memory>
#include <span>
#include <vector>
#include <source_location>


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
std::string longName(std::size_t i)
{
    return "entity_with_a_long_name_" + std::to_string(i);
}

// is_unique: every pair of types is compared, not only the first one with the rest
compileTimeAssertion(MP::is_unique_v<int>);
compileTimeAssertion(MP::is_unique_v<int, float, double>);
compileTimeAssertion(!MP::is_unique_v<int, int>);
compileTimeAssertion(!MP::is_unique_v<int, float, float>);
compileTimeAssertion(!MP::is_unique_v<int, float, int>);

// Chunk pool. Runs first: the counters assume a pool that has never been used
void testChunkPool()
{
    // LIFO reuse: a returned chunk is the next one handed out
    Swelter::Chunk* first = Swelter::ChunkPool::allocate();
    Swelter::ChunkPool::deallocate(first);
    Swelter::Chunk* reused = Swelter::ChunkPool::allocate();
    debugAssertion(first == reused);
    debugAssertion(Swelter::ChunkPool::ownedCount() == 1);
    debugAssertion(Swelter::ChunkPool::freeCount() == 0);
    Swelter::ChunkPool::deallocate(reused);

    // Alignment and no overlap between any pair of chunks
    std::array<Swelter::Chunk*, 5> chunks;
    for (auto& chunk : chunks)
    {
        chunk = Swelter::ChunkPool::allocate();
    }

    for (std::size_t i{}; i < chunks.size(); ++i)
    {
        [[maybe_unused]] const auto a = reinterpret_cast<std::uintptr_t>(chunks[i]);
        debugAssertion(a % Swelter::COLUMN_ALIGN == 0);

        for (std::size_t j = i + 1; j < chunks.size(); ++j)
        {
            [[maybe_unused]] const auto b = reinterpret_cast<std::uintptr_t>(chunks[j]);
            debugAssertion(std::max(a, b) - std::min(a, b) >= Swelter::CHUNK_SIZE);
        }
    }

    // Counters: the first chunk was reused, so only 5 were ever allocated
    debugAssertion(Swelter::ChunkPool::ownedCount() == chunks.size());
    debugAssertion(Swelter::ChunkPool::freeCount() == 0);

    for (std::size_t i{}; i < 4; ++i)
    {
        Swelter::ChunkPool::deallocate(chunks[i]);
    }
    debugAssertion(Swelter::ChunkPool::ownedCount() == 5);
    debugAssertion(Swelter::ChunkPool::freeCount() == 4);

    // Allocating again must reuse a free chunk, not allocate a new one
    chunks[0] = Swelter::ChunkPool::allocate();
    debugAssertion(Swelter::ChunkPool::ownedCount() == 5);
    debugAssertion(Swelter::ChunkPool::freeCount() == 3);
}

// Layout, archetype rows and columns, removeRow and the archetype destructor.
// Runs right after testChunkPool: it relies on the chunks that test left in the pool
void testArchetype()
{
    Swelter::CmpRegistry::registerComponents<Position, Health>();
    std::vector<Swelter::ComponentInfo> g;
    g.push_back(Swelter::CmpRegistry::info<Position>());
    g.push_back(Swelter::CmpRegistry::info<Health>());
    Swelter::ArchetypeLayout layout = Swelter::computeLayout(g);
    debugAssertion(layout.capacity == 816);
    debugAssertion(layout.offsets[0] == 6528);
    debugAssertion(layout.offsets[1] == 13056);

    // Archetype: chunks are only requested when the first row arrives
    std::vector<Swelter::CmpId_t> ids = { Swelter::CmpRegistry::id<Position>(),Swelter::CmpRegistry::id<Health>() };
    std::ranges::sort(ids);
    Swelter::Archetype arch{ ids };
    const std::uint32_t capacity = arch.layout.capacity;
    debugAssertion(arch.getChunks().empty());
    debugAssertion(arch.bitset.test(Swelter::CmpRegistry::id<Position>()));
    debugAssertion(arch.bitset.test(Swelter::CmpRegistry::id<Health>()));
    debugAssertion(arch.bitset.count() == 2);

    // Fill exactly one chunk: every row lands in chunk 0, in order
    for (std::size_t i{}; i < capacity; ++i)
    {
        [[maybe_unused]] Swelter::RowLocation info = arch.addRow(Swelter::Entity{ static_cast<std::uint32_t>(i),static_cast<std::uint32_t>(i) });
        debugAssertion(info.chunk_idx == 0 && info.row == i);
    }
    debugAssertion(arch.getChunks().size() == 1);
    debugAssertion(arch.getChunks()[0].count == capacity);

    // One more row opens a second chunk at row 0
    [[maybe_unused]] Swelter::RowLocation extra = arch.addRow(Swelter::Entity{ capacity });
    debugAssertion(extra.chunk_idx == 1 && extra.row == 0);
    debugAssertion(arch.getChunks().size() == 2);
    debugAssertion(arch.getChunks()[1].count == 1);

    // The archetype took its 2 chunks from the free list of the pool (5 owned, 3 free before)
    debugAssertion(Swelter::ChunkPool::ownedCount() == 5);
    debugAssertion(Swelter::ChunkPool::freeCount() == 1);

    // Entity column: each row holds the entity it was added with
    for (std::size_t c{}; c < arch.getChunks().size(); ++c)
    {
        const auto& desc = arch.getChunks()[c];
        [[maybe_unused]] const std::span<Swelter::Entity> entities = arch.getEntities(c);
        for (std::size_t r{}; r < desc.count; ++r)
        {
            debugAssertion(entities[r].index == c * capacity + r);
        }
    }

    // Component columns: start where the layout says and are aligned
    Position* pos_col = arch.getColumn<Position>(0);
    Health* hp_col = arch.getColumn<Health>(0);
    debugAssertion(reinterpret_cast<std::byte*>(pos_col) == arch.getChunks()[0].chunk->data + arch.layout.offsets[0]);
    debugAssertion(reinterpret_cast<std::byte*>(hp_col) == arch.getChunks()[0].chunk->data + arch.layout.offsets[1]);
    debugAssertion(reinterpret_cast<std::uintptr_t>(pos_col) % Swelter::COLUMN_ALIGN == 0);
    debugAssertion(reinterpret_cast<std::uintptr_t>(hp_col) % Swelter::COLUMN_ALIGN == 0);

    // Write every row of chunk 0, then read everything back
    for (std::size_t i{}; i < capacity; ++i)
    {
        std::construct_at(pos_col + i, Position{ static_cast<float>(i), static_cast<float>(i) + 0.5f });
        std::construct_at(hp_col + i, Health{ static_cast<float>(i) * 2 });
    }
    for (std::size_t i{}; i < capacity; ++i)
    {
        debugAssertion(pos_col[i].x == static_cast<float>(i));
        debugAssertion(pos_col[i].y == static_cast<float>(i) + 0.5f);
        debugAssertion(hp_col[i].h == static_cast<float>(i) * 2);
    }

    // Columns of different chunks are independent
    std::construct_at(arch.getColumn<Health>(1), Health{ -1.f });
    debugAssertion(arch.getColumn<Health>(1)->h == -1.f);
    debugAssertion(hp_col[0].h == 0.f);

    // removeRow: archetype with trivial (Position, Health) and non trivial (Name) components
    std::vector<Swelter::CmpId_t> rm_ids = { Swelter::CmpRegistry::id<Position>(),
                                                         Swelter::CmpRegistry::id<Health>(),
                                                         Swelter::CmpRegistry::id<Name>() };
    std::ranges::sort(rm_ids);
    Swelter::Archetype rm_arch{ rm_ids };
    const std::uint32_t rm_cap = rm_arch.layout.capacity;

    // Full chunk 0 plus 2 rows in chunk 1. Row data depends on the entity, so a moved row can be recognised
    const std::size_t rm_rows = rm_cap + 2;
    for (std::size_t i{}; i < rm_rows; ++i)
    {
        auto [c, r] = rm_arch.addRow(Swelter::Entity{ static_cast<std::uint32_t>(i),static_cast<std::uint32_t>(i) });
        std::construct_at(rm_arch.getColumn<Position>(c) + r, Position{ static_cast<float>(i), static_cast<float>(i) });
        std::construct_at(rm_arch.getColumn<Health>(c) + r, Health{ static_cast<float>(i) * 2 });
        std::construct_at(rm_arch.getColumn<Name>(c) + r, Name{ longName(i) });
    }
    debugAssertion(rm_arch.getChunks().size() == 2);
    debugAssertion(rm_arch.getChunks()[1].count == 2);
    [[maybe_unused]] const std::size_t free_before = Swelter::ChunkPool::freeCount();

    // 1. Remove a middle row: the last row of the last chunk (entity rm_rows - 1) fills the hole
    [[maybe_unused]] std::optional<Swelter::Entity> moved = rm_arch.removeRow(0, 5);
    [[maybe_unused]] const std::uint32_t last_e = rm_rows - 1;
    debugAssertion(moved.has_value() && moved->index == last_e);
    debugAssertion(rm_arch.getEntities(0)[5].index == last_e);
    debugAssertion(rm_arch.getColumn<Position>(0)[5].x == static_cast<float>(last_e));
    debugAssertion(rm_arch.getColumn<Health>(0)[5].h == static_cast<float>(last_e) * 2);
    debugAssertion(rm_arch.getColumn<Name>(0)[5].s == longName(last_e));
    debugAssertion(rm_arch.getChunks()[1].count == 1);
    // Neighbour rows are untouched
    debugAssertion(rm_arch.getEntities(0)[4].index == 4 && rm_arch.getEntities(0)[6].index == 6);
    debugAssertion(rm_arch.getColumn<Name>(0)[6].s == longName(6));

    // 2. Remove the only row of chunk 1: it is the last row, nothing moves and the chunk goes back to the pool
    debugAssertion(!rm_arch.removeRow(1, 0).has_value());
    debugAssertion(rm_arch.getChunks().size() == 1);
    debugAssertion(rm_arch.getChunks()[0].count == rm_cap);
    debugAssertion(Swelter::ChunkPool::freeCount() == free_before + 1);

    // 3. Remove the last row of chunk 0: nothing moves
    debugAssertion(!rm_arch.removeRow(0, rm_cap - 1).has_value());
    debugAssertion(rm_arch.getChunks()[0].count == rm_cap - 1);

    // 4. Remove a middle row when the last row is in the same chunk
    [[maybe_unused]] const std::uint64_t same_chunk_last = rm_arch.getEntities(0)[rm_cap - 2].index;
    moved = rm_arch.removeRow(0, 10);
    debugAssertion(moved.has_value() && moved->index == same_chunk_last);
    debugAssertion(rm_arch.getEntities(0)[10].index == same_chunk_last);
    debugAssertion(rm_arch.getColumn<Name>(0)[10].s == longName(same_chunk_last));
    debugAssertion(rm_arch.getChunks()[0].count == rm_cap - 2);

    // Destructor: every non trivial component is destroyed exactly once and every chunk goes back to the pool
    [[maybe_unused]] std::size_t free_before_dtor = 0;
    [[maybe_unused]] std::size_t dtor_chunks = 0;
    {
        std::vector<Swelter::CmpId_t> tr_ids = { Swelter::CmpRegistry::id<Position>(),
                                                             Swelter::CmpRegistry::id<Tracked>() };
        std::ranges::sort(tr_ids);
        Swelter::Archetype tr_arch{ tr_ids };
        const std::uint32_t tr_cap = tr_arch.layout.capacity;

        // 2 full chunks and 3 rows in a third one
        const std::size_t tr_rows = 2 * tr_cap + 3;
        for (std::size_t i{}; i < tr_rows; ++i)
        {
            auto [c, r] = tr_arch.addRow(Swelter::Entity{ static_cast<std::uint32_t>(i),static_cast<std::uint32_t>(i) });
            std::construct_at(tr_arch.getColumn<Position>(c) + r, Position{ static_cast<float>(i), 0.f });
            std::construct_at(tr_arch.getColumn<Tracked>(c) + r, static_cast<int>(i));
        }
        debugAssertion(tr_arch.getChunks().size() == 3);
        debugAssertion(Tracked::alive == static_cast<int>(tr_rows));

        // removeRow neither loses nor duplicates objects: one less alive per removed row
        tr_arch.removeRow(0, 7);                                    // middle row, the last row moves into it
        debugAssertion(Tracked::alive == static_cast<int>(tr_rows) - 1);
        debugAssertion(tr_arch.getColumn<Tracked>(0)[7].value == static_cast<int>(tr_rows) - 1);
        tr_arch.removeRow(2, tr_arch.getChunks()[2].count - 1);    // last row, nothing moves
        debugAssertion(Tracked::alive == static_cast<int>(tr_rows) - 2);

        free_before_dtor = Swelter::ChunkPool::freeCount();
        dtor_chunks = tr_arch.getChunks().size();
    }
    debugAssertion(Tracked::alive == 0);
    debugAssertion(Swelter::ChunkPool::freeCount() == free_before_dtor + dtor_chunks);
}

// Entity table: reserve, release, pages, free list, isAlive and place
void testEntityTable()
{
    Swelter::EntityTable table;

    [[maybe_unused]] Swelter::Entity e0 = table.reserve();
    [[maybe_unused]] Swelter::Entity e1 = table.reserve();
    [[maybe_unused]] Swelter::Entity e2 = table.reserve();
    debugAssertion(e0.index == 0 && e0.generation == 0);
    debugAssertion(e1.index == 1 && e1.generation == 0);
    debugAssertion(e2.index == 2 && e2.generation == 0);
    table.release(e2);
    [[maybe_unused]] Swelter::Entity e3 = table.reserve();
    debugAssertion(e3.index == 2 && e3.generation == 1);
    table.release(e3);
    [[maybe_unused]] Swelter::Entity e4 = table.reserve();
    debugAssertion(e4.index == 2 && e4.generation == 2);

    // Null entity: a default constructed Entity is the null one
    debugAssertion(Swelter::Entity{} == Swelter::NULL_ENTITY);
    debugAssertion(e0 != Swelter::NULL_ENTITY);

    // LIFO with two free indices: the last released comes back first, then a new index
    table.release(e0);
    table.release(e1);
    [[maybe_unused]] Swelter::Entity r1 = table.reserve();
    [[maybe_unused]] Swelter::Entity r0 = table.reserve();
    [[maybe_unused]] Swelter::Entity fresh = table.reserve();
    debugAssertion(r1.index == 1 && r1.generation == 1);
    debugAssertion(r0.index == 0 && r0.generation == 1);
    debugAssertion(fresh.index == 3 && fresh.generation == 0);

    // Pages: indices keep growing across the page boundary
    Swelter::EntityTable paged;
    const std::size_t paged_count = Swelter::ENTITY_PAGE_SIZE + 1;
    std::vector<Swelter::Entity> paged_es;
    for (std::size_t i{}; i < paged_count; ++i)
    {
        paged_es.push_back(paged.reserve());
        debugAssertion(paged_es.back().index == i && paged_es.back().generation == 0);
    }

    // Free list across pages: release one index from page 1, then one from page 0
    paged.release(paged_es[Swelter::ENTITY_PAGE_SIZE]);
    paged.release(paged_es[5]);
    [[maybe_unused]] Swelter::Entity from_p0 = paged.reserve();
    [[maybe_unused]] Swelter::Entity from_p1 = paged.reserve();
    debugAssertion(from_p0.index == 5 && from_p0.generation == 1);
    debugAssertion(from_p1.index == Swelter::ENTITY_PAGE_SIZE && from_p1.generation == 1);
    paged_es[5] = from_p0;
    paged_es[Swelter::ENTITY_PAGE_SIZE] = from_p1;

    // Long free list: release everything in order, it comes back in reverse order
    for (const Swelter::Entity& e : paged_es)
    {
        paged.release(e);
    }
    for (std::size_t i{}; i < paged_count; ++i)
    {
        [[maybe_unused]] Swelter::Entity e = paged.reserve();
        [[maybe_unused]] const Swelter::Entity& old = paged_es[paged_count - 1 - i];
        debugAssertion(e.index == old.index && e.generation == old.generation + 1);
    }
    // Free list empty again: the next index is a new one
    [[maybe_unused]] Swelter::Entity next_new = paged.reserve();
    debugAssertion(next_new.index == paged_count);

    // isAlive: the generation tells a live handle from an old copy with the same index
    debugAssertion(table.isAlive(e4));
    debugAssertion(!table.isAlive(e3));                         // same index as e4, older generation
    debugAssertion(!table.isAlive(e0) && !table.isAlive(e1));   // released, their indices are reused by r0 and r1
    debugAssertion(table.isAlive(r0) && table.isAlive(r1));
    debugAssertion(!table.isAlive(Swelter::NULL_ENTITY));
    debugAssertion(!table.isAlive(Swelter::Entity{ 100, 0 }));    // index never handed out

    // place, location and isPlaced: a reserved entity has no row until it is placed
    debugAssertion(!table.isPlaced(fresh));
    table.place(fresh, 7, Swelter::RowLocation{ 2, 3 });
    debugAssertion(table.isPlaced(fresh));
    [[maybe_unused]] const Swelter::EntityLocation fresh_loc = table.location(fresh);
    debugAssertion(fresh_loc.archetype == 7);
    debugAssertion(fresh_loc.location.chunk_idx == 2 && fresh_loc.location.row == 3);

    // A reused index starts unplaced again
    table.release(fresh);
    [[maybe_unused]] Swelter::Entity fresh_again = table.reserve();
    debugAssertion(fresh_again.index == fresh.index && fresh_again.generation == fresh.generation + 1);
    debugAssertion(!table.isPlaced(fresh_again));

#ifdef HS_DEBUG_MODE
    // Retirement: an index whose generation reaches the max never goes back to the free list
    Swelter::EntityTable retire;
    [[maybe_unused]] const Swelter::Entity victim = retire.reserve();
    retire.debugSetGeneration(victim.index, UINT32_MAX - 1);
    [[maybe_unused]] const Swelter::Entity last_gen{ victim.index, UINT32_MAX - 1 };
    debugAssertion(!retire.isAlive(victim));
    debugAssertion(retire.isAlive(last_gen));
    retire.release(last_gen);
    debugAssertion(!retire.isAlive(last_gen));

    [[maybe_unused]] const Swelter::Entity not_retired = retire.reserve();
    debugAssertion(not_retired.index == victim.index + 1 && not_retired.generation == 0);  // new index, not the retired one
    // Control: a normal index does go back to the free list
    retire.release(not_retired);
    [[maybe_unused]] const Swelter::Entity reused_again = retire.reserve();
    debugAssertion(reused_again.index == not_retired.index && reused_again.generation == 1);
#endif
}

// Entity table + archetype by hand, without the world
void testTableArchetypeIntegration()
{
    {
        std::vector<Swelter::CmpId_t> it_ids = { Swelter::CmpRegistry::id<Position>(),
                                                             Swelter::CmpRegistry::id<Name>() };
        std::ranges::sort(it_ids);
        Swelter::Archetype it_arch{ it_ids };
        const Swelter::ArchetypeId_t it_arch_id = 0;
        Swelter::EntityTable it_table;

        // 2 full chunks and 5 rows in a third one. Fresh table: index i is the i-th entity created
        const std::size_t it_rows = 2 * it_arch.layout.capacity + 5;
        std::vector<Swelter::Entity> it_es;
        for (std::size_t i{}; i < it_rows; ++i)
        {
            const Swelter::Entity e = it_table.reserve();
            const Swelter::RowLocation loc = it_arch.addRow(e);
            std::construct_at(it_arch.getColumn<Position>(loc.chunk_idx) + loc.row, Position{ static_cast<float>(e.index), 0.f });
            std::construct_at(it_arch.getColumn<Name>(loc.chunk_idx) + loc.row, Name{ longName(e.index) });
            it_table.place(e, it_arch_id, loc);
            it_es.push_back(e);
        }

        // Destroy one entity: remove its row, fix the entity moved into the hole, release its id
        auto destroy = [&](const Swelter::Entity victim_e)
            {
                const Swelter::EntityLocation loc = it_table.location(victim_e);
                if (const std::optional<Swelter::Entity> moved_e = it_arch.removeRow(loc.location.chunk_idx, loc.location.row))
                {
                    it_table.place(*moved_e, it_arch_id, loc.location);
                }
                it_table.release(victim_e);
            };

        // Every third entity: holes in every chunk, rows moved from the last chunk into the first ones
        [[maybe_unused]] std::size_t destroyed = 0;
        for (std::size_t i{}; i < it_rows; i += 3)
        {
            destroy(it_es[i]);
            ++destroyed;
        }
        // The last row of the archetype: nothing moves
        const std::span<const Swelter::Entity> last_chunk = std::as_const(it_arch).getEntities(it_arch.getChunks().size() - 1);
        destroy(last_chunk.back());
        ++destroyed;

        // Every live entity is where the table says, with its own components
        [[maybe_unused]] std::size_t live = 0;
        for (const Swelter::Entity& e : it_es)
        {
            if (!it_table.isAlive(e)) continue;
            ++live;

            [[maybe_unused]] const Swelter::EntityLocation loc = it_table.location(e);
            debugAssertion(loc.archetype == it_arch_id);
            debugAssertion(it_arch.getEntities(loc.location.chunk_idx)[loc.location.row] == e);
            debugAssertion(it_arch.getColumn<Position>(loc.location.chunk_idx)[loc.location.row].x == static_cast<float>(e.index));
            debugAssertion(it_arch.getColumn<Name>(loc.location.chunk_idx)[loc.location.row].s == longName(e.index));
        }

        // Rows in the archetype == live entities in the table
        [[maybe_unused]] std::size_t rows = 0;
        for (const auto& desc : it_arch.getChunks())
        {
            rows += desc.count;
        }
        debugAssertion(live == it_rows - destroyed);
        debugAssertion(rows == live);
    }
}

// World: archetype lookup and graph edges (needs the debug-only accessors)
void testWorldGraph()
{
#ifdef HS_DEBUG_MODE
    using Swelter::CmpRegistry;

    Swelter::World w;
    const Swelter::ArchetypeId_t root = 0;
    const Swelter::CmpId_t pos = CmpRegistry::id<Position>();
    const Swelter::CmpId_t hp = CmpRegistry::id<Health>();
    const Swelter::CmpId_t tag = CmpRegistry::id<TPlayer>();

    // A new world only has the root archetype: no components
    debugAssertion(w.debugArchetypeCount() == 1);
    debugAssertion(w.debugArchetype(root).ids.empty());

    // Cold path: the same list gives the same archetype, a different one creates a new archetype
    std::vector<Swelter::CmpId_t> pos_hp_ids = { pos, hp };
    std::ranges::sort(pos_hp_ids);
    [[maybe_unused]] const Swelter::ArchetypeId_t pos_hp = w.debugFindOrCreateArchetype(pos_hp_ids);
    debugAssertion(w.debugFindOrCreateArchetype(pos_hp_ids) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 2);
    debugAssertion(w.debugFindOrCreateArchetype({}) == root);

    // root + Position: the first time creates the archetype and the edge
    [[maybe_unused]] const Swelter::ArchetypeId_t only_pos = w.debugArchetypeWith(root, pos);
    debugAssertion(w.debugArchetypeCount() == 3);
    debugAssertion(w.debugArchetype(only_pos).ids == std::vector<Swelter::CmpId_t>{pos});
    debugAssertion(w.debugArchetype(root).add_edges.size() == 1);

    // The second time follows the edge: no new archetype and no new edge
    debugAssertion(w.debugArchetypeWith(root, pos) == only_pos);
    debugAssertion(w.debugArchetypeCount() == 3);
    debugAssertion(w.debugArchetype(root).add_edges.size() == 1);

    // The inverse edge was stored too: removing Position goes back to the root without creating anything
    debugAssertion(w.debugArchetype(only_pos).remove_edges.size() == 1);
    debugAssertion(w.debugArchetypeWithout(only_pos, pos) == root);
    debugAssertion(w.debugArchetypeCount() == 3);

    // The order components are added in doesn't matter: {Position} + Health == {Health} + Position
    debugAssertion(w.debugArchetypeWith(only_pos, hp) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 3);                              // pos_hp already existed
    [[maybe_unused]] const Swelter::ArchetypeId_t only_hp = w.debugArchetypeWith(root, hp);
    debugAssertion(w.debugArchetypeCount() == 4);
    debugAssertion(w.debugArchetypeWith(only_hp, pos) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 4);

    // Removing walks back through the inverse edges created above
    debugAssertion(w.debugArchetypeWithout(pos_hp, hp) == only_pos);
    debugAssertion(w.debugArchetypeWithout(pos_hp, pos) == only_hp);
    debugAssertion(w.debugArchetypeCount() == 4);

    // Adding a component it already has, or removing one it doesn't have: same archetype, no edges stored
    [[maybe_unused]] const std::size_t pos_hp_add_edges = w.debugArchetype(pos_hp).add_edges.size();
    debugAssertion(w.debugArchetypeWith(pos_hp, pos) == pos_hp);
    debugAssertion(w.debugArchetype(pos_hp).add_edges.size() == pos_hp_add_edges);
    [[maybe_unused]] const std::size_t root_remove_edges = w.debugArchetype(root).remove_edges.size();
    debugAssertion(w.debugArchetypeWithout(root, pos) == root);
    debugAssertion(w.debugArchetype(root).remove_edges.size() == root_remove_edges);

    // A tag is part of the identity: {Position} and {Position, TPlayer} are different archetypes
    [[maybe_unused]] const Swelter::ArchetypeId_t pos_tag = w.debugArchetypeWith(only_pos, tag);
    debugAssertion(pos_tag != only_pos);
    debugAssertion(w.debugArchetype(pos_tag).bitset.test(tag));
    debugAssertion(w.debugArchetypeWithout(pos_tag, tag) == only_pos);
#endif
}

// World: create, get and has
void testWorldCreate()
{
    Swelter::World w;

    // rvalues
    [[maybe_unused]] const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Health{ 3.f });
    debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
    debugAssertion(w.get<Health>(e).h == 3.f);
    debugAssertion(w.has<Position>(e) && w.has<Health>(e));
    debugAssertion(!w.has<Name>(e) && !w.has<TPlayer>(e));

    // get returns a reference into the chunk: writing through it changes the stored value
    w.get<Health>(e).h = 10.f;
    debugAssertion(w.get<Health>(e).h == 10.f);

    // const get
    [[maybe_unused]] const Swelter::World& cw = w;
    debugAssertion(cw.get<Position>(e).y == 2.f);

    // lvalues and const lvalues are copied, the originals are untouched
    Position p{ 5.f, 6.f };
    const Health h{ 7.f };
    [[maybe_unused]] const Swelter::Entity e_lvalue = w.create(p, h);
    debugAssertion(w.get<Position>(e_lvalue).x == 5.f && w.get<Health>(e_lvalue).h == 7.f);
    w.get<Position>(e_lvalue).x = -1.f;
    debugAssertion(p.x == 5.f);

    // Non trivial component
    [[maybe_unused]] const Swelter::Entity e_name = w.create(Name{ longName(1) });
    debugAssertion(w.get<Name>(e_name).s == longName(1));

    // Tags have no data, but has() sees them
    [[maybe_unused]] const Swelter::Entity e_tag = w.create(Position{}, TPlayer{});
    debugAssertion(w.has<TPlayer>(e_tag) && w.has<Position>(e_tag));

    // No components: the entity lives in the root archetype
    [[maybe_unused]] const Swelter::Entity e_empty = w.create();
    debugAssertion(!w.has<Position>(e_empty));

    // Different entities get different ids
    debugAssertion(e != e_lvalue && e_lvalue != e_name);

#ifdef HS_DEBUG_MODE
    // The order of the arguments doesn't matter: same archetype
    [[maybe_unused]] const Swelter::Entity e_swapped = w.create(Health{ 1.f }, Position{ 2.f, 3.f });
    debugAssertion(w.debugArchetypeOf(e_swapped) == w.debugArchetypeOf(e));
    debugAssertion(w.debugArchetypeOf(e_lvalue) == w.debugArchetypeOf(e));
    debugAssertion(w.get<Position>(e_swapped).y == 3.f);

    debugAssertion(w.debugArchetypeOf(e_tag) != w.debugArchetypeOf(e));
    debugAssertion(w.debugArchetypeOf(e_empty) == 0);
#endif
}

// World: destroy
void testWorldDestroy()
{
    [[maybe_unused]] const int alive_before = Tracked::alive;
    {
        Swelter::World w;

        // Only the components stored in the world count: the temporaries passed to create are already destroyed
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }
        debugAssertion(Tracked::alive == alive_before + 3);

        debugAssertion(w.valid(es[0]) && w.valid(es[1]) && w.valid(es[2]));
        debugAssertion(!w.valid(Swelter::NULL_ENTITY));

        // Destroy the first one: the last row (es[2]) fills its hole and the table follows it
        w.destroy(es[0]);
        debugAssertion(!w.valid(es[0]));
        debugAssertion(w.valid(es[1]) && w.valid(es[2]));
        debugAssertion(Tracked::alive == alive_before + 2);
        debugAssertion(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        debugAssertion(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        // Destroy the last row: nothing moves
        w.destroy(es[2]);
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Tracked>(es[1]).value == 1);

        // The released index is reused (LIFO) with the next generation
        [[maybe_unused]] const Swelter::Entity reused = w.create(Position{}, Tracked{ 9 });
        debugAssertion(reused.index == es[2].index && reused.generation == es[2].generation + 1);
        debugAssertion(w.valid(reused) && !w.valid(es[2]));     // same index, only the new handle is valid
        debugAssertion(w.get<Tracked>(reused).value == 9);
        debugAssertion(Tracked::alive == alive_before + 2);

        // Entity without components (root archetype)
        const Swelter::Entity empty = w.create();
        debugAssertion(w.valid(empty));
        w.destroy(empty);
        debugAssertion(!w.valid(empty));
    }
    // The world destructor destroys the components still alive
    debugAssertion(Tracked::alive == alive_before);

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
            debugAssertion(w.valid(es[i]) == alive[i]);
            if (!alive[i]) continue;
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
        }
    }

    // Destroying a dead entity stops the program in debug (runTimeAssertion), so it is not tested here
}

// World: add and remove (moving an entity between archetypes)
void testWorldAddRemove()
{
    // Values survive every move, in both directions
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f });

        // rvalue
        w.add(e, Health{ 3.f });
        debugAssertion(w.has<Position>(e) && w.has<Health>(e));
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        debugAssertion(w.get<Health>(e).h == 3.f);

        // lvalue: copied, the original keeps its value
        Name name{ longName(1) };
        w.add(e, name);
        debugAssertion(name.s == longName(1));
        debugAssertion(w.get<Name>(e).s == longName(1));
        debugAssertion(w.get<Position>(e).y == 2.f && w.get<Health>(e).h == 3.f);

        // Remove them one by one, down to the root archetype
        w.remove<Health>(e);
        debugAssertion(!w.has<Health>(e));
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Name>(e).s == longName(1));

        w.remove<Name>(e);
        debugAssertion(!w.has<Name>(e) && w.get<Position>(e).y == 2.f);

        w.remove<Position>(e);
        debugAssertion(!w.has<Position>(e));
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == 0);
#endif

        // From the root archetype, with a const lvalue
        const Health h{ 8.f };
        w.add(e, h);
        debugAssertion(w.get<Health>(e).h == 8.f);
    }

    // Live instances: a move creates and destroys nothing beyond the component added or removed
    [[maybe_unused]] const int alive_before = Tracked::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Tracked{ 7 });
        debugAssertion(Tracked::alive == alive_before + 1);

        // Only Tracked is removed. Together with the next block, both orders of the IDs are covered
        w.remove<Tracked>(e);
        debugAssertion(Tracked::alive == alive_before);
        debugAssertion(w.get<Position>(e).x == 1.f);

        w.add(e, Tracked{ 8 });
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Tracked>(e).value == 8 && w.get<Position>(e).y == 2.f);

        // Tracked is moved, not removed
        w.remove<Position>(e);
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Tracked>(e).value == 8);

        w.add(e, Health{ 1.f });
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Tracked>(e).value == 8);

        // Last component of the destination list: the rest of the source must still be destroyed
        const Swelter::Entity only = w.create(Tracked{ 9 });
        debugAssertion(Tracked::alive == alive_before + 2);
        w.remove<Tracked>(only);
        debugAssertion(Tracked::alive == alive_before + 1);
    }
    // The world destructor destroys what was left, at its new location
    debugAssertion(Tracked::alive == alive_before);

    // Adding a component it already has overwrites the value without moving the entity
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Tracked{ 1 }, Position{});
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
        const std::size_t arch_count = w.debugArchetypeCount();
#endif
        w.add(e, Tracked{ 2 });
        debugAssertion(w.get<Tracked>(e).value == 2);
        debugAssertion(Tracked::alive == alive_before + 1);

        Tracked lvalue{ 3 };
        w.add(e, lvalue);
        debugAssertion(w.get<Tracked>(e).value == 3 && lvalue.value == 3);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == arch);
        debugAssertion(w.debugArchetypeCount() == arch_count);
#endif

        // Removing a component it doesn't have changes nothing
        w.remove<Health>(e);
        debugAssertion(w.get<Tracked>(e).value == 3);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == arch);
#endif
    }
    debugAssertion(Tracked::alive == alive_before);

    // The last row of the source archetype fills the hole and the table follows it
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }

        w.remove<Position>(es[0]);
        debugAssertion(w.get<Tracked>(es[0]).value == 0);
        debugAssertion(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        debugAssertion(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        // Now es[2] is at row 0 and es[1] is the last row: moving the last row moves nothing else
        w.remove<Position>(es[1]);
        debugAssertion(w.get<Tracked>(es[1]).value == 1);
        debugAssertion(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        debugAssertion(Tracked::alive == alive_before + 3);

        // destroy still finds a moved entity
        w.destroy(es[0]);
        debugAssertion(Tracked::alive == alive_before + 2);
        debugAssertion(w.get<Tracked>(es[1]).value == 1);
    }
    debugAssertion(Tracked::alive == alive_before);

    // Tags have no column, but they change the archetype
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 4.f, 5.f });
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t no_tag = w.debugArchetypeOf(e);
#endif
        w.add(e, TPlayer{});
        debugAssertion(w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t with_tag = w.debugArchetypeOf(e);
        debugAssertion(with_tag != no_tag);
#endif

        // Adding it again does nothing
        w.add(e, TPlayer{});
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == with_tag);
#endif

        // The tag is kept while another component is removed and added
        w.remove<Position>(e);
        debugAssertion(w.has<TPlayer>(e) && !w.has<Position>(e));
        w.add(e, Position{ 6.f, 7.f });
        debugAssertion(w.has<TPlayer>(e) && w.get<Position>(e).y == 7.f);

        w.remove<TPlayer>(e);
        debugAssertion(!w.has<TPlayer>(e) && w.get<Position>(e).x == 6.f);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == no_tag);
#endif

        // Only a tag left: removing it goes back to the root
        const Swelter::Entity only_tag = w.create(TPlayer{});
        w.remove<TPlayer>(only_tag);
        debugAssertion(!w.has<TPlayer>(only_tag));
    }

#ifdef HS_DEBUG_MODE
    // Going and coming back follows the edges: no new archetypes
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{});
        const Swelter::ArchetypeId_t start = w.debugArchetypeOf(e);

        w.add(e, Health{ 1.f });
        const std::size_t arch_count = w.debugArchetypeCount();

        w.remove<Health>(e);
        debugAssertion(w.debugArchetypeOf(e) == start);
        w.add(e, Health{ 2.f });
        w.remove<Health>(e);
        debugAssertion(w.debugArchetypeOf(e) == start);
        debugAssertion(w.debugArchetypeCount() == arch_count);
    }
#endif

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
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
            debugAssertion(w.has<Health>(es[i]) == (i % 2 == 0));
        }

        for (std::size_t i{}; i < count; i += 2)
        {
            debugAssertion(w.get<Health>(es[i]).h == static_cast<float>(i));
            w.remove<Health>(es[i]);
        }
        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(!w.has<Health>(es[i]));
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
        }
    }
}

// Bundles: registry and archetype graph edges
void testBundleGraph()
{
    using Swelter::BundleRegistry;
    using Swelter::CmpId_t;
    using Swelter::CmpRegistry;

    [[maybe_unused]] const CmpId_t pos = CmpRegistry::id<Position>();
    [[maybe_unused]] const CmpId_t hp = CmpRegistry::id<Health>();
    [[maybe_unused]] const CmpId_t name = CmpRegistry::id<Name>();
    [[maybe_unused]] const CmpId_t tag = CmpRegistry::id<TPlayer>();
    [[maybe_unused]] auto sorted = [](std::vector<CmpId_t> v) { std::ranges::sort(v); return v; };

    // Registry: the id is stable and the stored ids are sorted, whatever the order of the types
    [[maybe_unused]] const Swelter::BundleId_t b_ph = BundleRegistry::id<Position, Health>();
    debugAssertion((BundleRegistry::id<Position, Health>() == b_ph));
    debugAssertion(BundleRegistry::ids(b_ph) == sorted({ pos, hp }));
    debugAssertion((BundleRegistry::ids(BundleRegistry::id<Health, Position>()) == sorted({ pos, hp })));
    [[maybe_unused]] const Swelter::BundleId_t b_hn = BundleRegistry::id<Health, Name>();
    debugAssertion(b_hn != b_ph);
    [[maybe_unused]] const Swelter::BundleId_t b_pt = BundleRegistry::id<Position, TPlayer>();
    debugAssertion(BundleRegistry::ids(b_pt) == sorted({ pos, tag }));
    [[maybe_unused]] const Swelter::BundleId_t b_empty = BundleRegistry::id<>();
    debugAssertion(BundleRegistry::ids(b_empty).empty());

#ifdef HS_DEBUG_MODE
    Swelter::World w;
    const Swelter::ArchetypeId_t root = 0;

    // root + {Position, Health}: one archetype, one bundle edge and nothing else
    const Swelter::ArchetypeId_t pos_hp = w.debugArchetypeWithBundle(root, b_ph);
    debugAssertion(w.debugArchetypeCount() == 2);
    debugAssertion(w.debugArchetype(pos_hp).ids == sorted({ pos, hp }));
    debugAssertion(w.debugArchetype(root).bundle_add_edges.size() == 1);
    debugAssertion(w.debugArchetype(root).add_edges.empty());               // component edges are untouched
    debugAssertion(w.debugArchetype(pos_hp).bundle_remove_edges.empty());   // no inverse edge
    debugAssertion(w.debugArchetype(pos_hp).remove_edges.empty());

    // The second time follows the edge
    debugAssertion(w.debugArchetypeWithBundle(root, b_ph) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 2);
    debugAssertion(w.debugArchetype(root).bundle_add_edges.size() == 1);

    // Same archetype as adding the components one by one
    const Swelter::ArchetypeId_t only_pos = w.debugArchetypeWith(root, pos);
    debugAssertion(w.debugArchetypeWith(only_pos, hp) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 3);

    // Several components in a single jump: no intermediate archetypes ({Position, Name} is never created)
    const Swelter::ArchetypeId_t pos_hp_name = w.debugArchetypeWithBundle(only_pos, b_hn);
    debugAssertion(w.debugArchetypeCount() == 4);
    debugAssertion(w.debugArchetype(pos_hp_name).ids == sorted({ pos, hp, name }));

    // Overlap: {Position} + {Position, Health} == {Position, Health}
    debugAssertion(w.debugArchetypeWithBundle(only_pos, b_ph) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 4);

    // It already has the whole bundle: same archetype
    debugAssertion(w.debugArchetypeWithBundle(pos_hp, b_ph) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 4);

    // Empty bundle: same archetype
    debugAssertion(w.debugArchetypeWithBundle(pos_hp, b_empty) == pos_hp);
    debugAssertion(w.debugArchetypeCount() == 4);

    // Removing a bundle
    const std::size_t pos_hp_name_remove_edges = w.debugArchetype(pos_hp_name).remove_edges.size();
    const Swelter::ArchetypeId_t only_name = w.debugArchetypeWithoutBundle(pos_hp_name, b_ph);
    debugAssertion(w.debugArchetype(only_name).ids == std::vector<CmpId_t>{name});
    debugAssertion(w.debugArchetypeCount() == 5);
    debugAssertion(w.debugArchetype(pos_hp_name).bundle_remove_edges.size() == 1);
    debugAssertion(w.debugArchetype(pos_hp_name).remove_edges.size() == pos_hp_name_remove_edges);
    debugAssertion(w.debugArchetypeWithoutBundle(pos_hp_name, b_ph) == only_name);
    debugAssertion(w.debugArchetype(pos_hp_name).bundle_remove_edges.size() == 1);

    // Only part of the bundle is present: the missing components are ignored
    debugAssertion(w.debugArchetypeWithoutBundle(only_pos, b_ph) == root);
    debugAssertion(w.debugArchetypeWithoutBundle(only_name, b_ph) == only_name);

    // None of them is present
    debugAssertion(w.debugArchetypeWithoutBundle(root, b_ph) == root);
    debugAssertion(w.debugArchetypeCount() == 5);

    // Why there is no inverse edge: {Position} + {Position, Health} lands in pos_hp,
    // but removing {Position, Health} from there goes to the root, not back to {Position}
    debugAssertion(w.debugArchetypeWithoutBundle(pos_hp, b_ph) == root);

    // A tag in a bundle is part of the identity
    const Swelter::ArchetypeId_t pos_tag = w.debugArchetypeWithBundle(root, b_pt);
    debugAssertion(pos_tag != only_pos);
    debugAssertion(w.debugArchetype(pos_tag).bitset.test(tag) && w.debugArchetype(pos_tag).bitset.test(pos));
    debugAssertion(w.debugArchetypeWithoutBundle(pos_tag, b_pt) == root);
#endif
}

// Bundles: references and cv-qualifiers don't create new bundles
void testBundleRegistryCvref()
{
    using Swelter::BundleRegistry;

    debugAssertion((BundleRegistry::id<const Position&, Health&&>() == BundleRegistry::id<Position, Health>()));
    debugAssertion(BundleRegistry::id<const Name>() == BundleRegistry::id<Name>());
}

// World: create, add and remove with several components (bundles)
void testWorldBundles()
{
#ifdef HS_DEBUG_MODE
    // create: the order of the types doesn't matter, and the second time only follows the edge
    {
        Swelter::World w;
        const Swelter::Entity a = w.create(Position{}, Health{});
        const std::size_t arch_count = w.debugArchetypeCount();
        const std::size_t root_edges = w.debugArchetype(0).bundle_add_edges.size();

        const Swelter::Entity b = w.create(Position{}, Health{});
        debugAssertion(w.debugArchetypeOf(b) == w.debugArchetypeOf(a));
        debugAssertion(w.debugArchetypeCount() == arch_count);
        debugAssertion(w.debugArchetype(0).bundle_add_edges.size() == root_edges);

        // <Health, Position> is another bundle (one more edge), but the same archetype
        const Swelter::Entity c = w.create(Health{}, Position{});
        debugAssertion(w.debugArchetypeOf(c) == w.debugArchetypeOf(a));
        debugAssertion(w.debugArchetypeCount() == arch_count);
    }
#endif

    // add with several components: one move, no intermediate archetypes
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f });
#ifdef HS_DEBUG_MODE
        const std::size_t arch_count = w.debugArchetypeCount();
#endif
        const Name name{ longName(1) };
        w.add(e, Health{ 3.f }, name);                // rvalue and const lvalue
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        debugAssertion(w.get<Health>(e).h == 3.f);
        debugAssertion(w.get<Name>(e).s == longName(1) && name.s == longName(1));
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeCount() == arch_count + 1);   // only {Position, Health, Name}
#endif
    }

    [[maybe_unused]] const int alive_before = Tracked::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 4.f, 5.f }, Tracked{ 1 });
        debugAssertion(Tracked::alive == alive_before + 1);

        // Overlap: Tracked is already there (overwritten), Health is new (constructed)
        w.add(e, Tracked{ 5 }, Health{ 2.f });
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Tracked>(e).value == 5 && w.get<Health>(e).h == 2.f);
        debugAssertion(w.get<Position>(e).x == 4.f);

        // It already has all of them: no move, values overwritten
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
#endif
        w.add(e, Health{ 7.f }, Tracked{ 6 });
        debugAssertion(w.get<Tracked>(e).value == 6 && w.get<Health>(e).h == 7.f);
        debugAssertion(Tracked::alive == alive_before + 1);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == arch);
#endif

        // Tags in a bundle: a new one changes the archetype, one it already has doesn't
        w.add(e, TPlayer{}, Name{ longName(2) });
        debugAssertion(w.has<TPlayer>(e) && w.get<Name>(e).s == longName(2));
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t with_tag = w.debugArchetypeOf(e);
#endif
        w.add(e, TPlayer{}, Health{ 9.f });
        debugAssertion(w.get<Health>(e).h == 9.f);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == with_tag);
#endif

        // Now e has {Position, Health, Name, Tracked, TPlayer}
        w.remove<Health, Name>(e);
        debugAssertion(!w.has<Health>(e) && !w.has<Name>(e));
        debugAssertion(w.get<Position>(e).y == 5.f && w.get<Tracked>(e).value == 6 && w.has<TPlayer>(e));
        debugAssertion(Tracked::alive == alive_before + 1);

        // Only part of the bundle is present: Health is ignored, Tracked is destroyed
        w.remove<Health, Tracked>(e);
        debugAssertion(!w.has<Tracked>(e));
        debugAssertion(Tracked::alive == alive_before);
        debugAssertion(w.get<Position>(e).x == 4.f);

        // None of them is present: nothing changes
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t before = w.debugArchetypeOf(e);
#endif
        w.remove<Health, Name>(e);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == before);
#endif

        // Removing everything goes back to the root
        w.remove<TPlayer, Position>(e);
        debugAssertion(!w.has<Position>(e) && !w.has<TPlayer>(e));
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == 0);
#endif

        // And from the root, a whole bundle at once
        w.add(e, Tracked{ 3 }, Position{ 8.f, 8.f });
        debugAssertion(w.get<Tracked>(e).value == 3 && w.get<Position>(e).x == 8.f);
        debugAssertion(Tracked::alive == alive_before + 1);
    }
    debugAssertion(Tracked::alive == alive_before);

    // The last row of the source fills the hole left by a bundle move
    {
        Swelter::World w;
        std::vector<Swelter::Entity> es;
        for (int i{}; i < 3; ++i)
        {
            es.push_back(w.create(Position{ static_cast<float>(i), 0.f }, Tracked{ i }));
        }

        w.add(es[0], Health{ 10.f }, Name{ longName(10) });
        debugAssertion(w.get<Tracked>(es[0]).value == 0 && w.get<Name>(es[0]).s == longName(10));
        debugAssertion(w.get<Tracked>(es[2]).value == 2 && w.get<Position>(es[2]).x == 2.f);
        debugAssertion(w.get<Tracked>(es[1]).value == 1 && w.get<Position>(es[1]).x == 1.f);

        w.remove<Position, Tracked>(es[2]);
        debugAssertion(w.get<Tracked>(es[1]).value == 1);
        debugAssertion(Tracked::alive == alive_before + 2);
    }
    debugAssertion(Tracked::alive == alive_before);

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
        debugAssertion(Tracked::alive == alive_before + static_cast<int>((count + 2) / 3));
        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
            debugAssertion(w.has<Tracked>(es[i]) == (i % 3 == 0));
            if (i % 3 == 0)
            {
                debugAssertion(w.get<Tracked>(es[i]).value == static_cast<int>(i));
                debugAssertion(w.get<Health>(es[i]).h == static_cast<float>(i));
            }
        }

        for (std::size_t i{}; i < count; i += 3)
        {
            w.remove<Tracked, Health>(es[i]);
        }
        debugAssertion(Tracked::alive == alive_before);
        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(!w.has<Health>(es[i]));
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
        }
    }
}

// World: add overwrites components that can't be assigned by rebuilding them in place
void testWorldAddNonAssignable()
{
    compileTimeAssertion(Swelter::Component<Fixed>);
    compileTimeAssertion(!std::is_copy_assignable_v<Fixed> && !std::is_move_assignable_v<Fixed>);

    [[maybe_unused]] const int alive_before = Fixed::alive;
    {
        Swelter::World w;
        const Swelter::Entity e = w.create(Position{ 1.f, 2.f }, Fixed{ 1 });
        debugAssertion(Fixed::alive == alive_before + 1);
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
#endif

        // rvalue: rebuilt with the new value, without moving the entity
        w.add(e, Fixed{ 2 });
        debugAssertion(w.get<Fixed>(e).value == 2);
        debugAssertion(Fixed::alive == alive_before + 1);
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == arch);
#endif

        // lvalue: copied, the original is untouched
        const Fixed f{ 3 };
        w.add(e, f);
        debugAssertion(w.get<Fixed>(e).value == 3 && f.value == 3);
        debugAssertion(Fixed::alive == alive_before + 2);

        // Overlapping bundle: Fixed is rebuilt, Health is constructed, Position keeps its value
        w.add(e, Fixed{ 4 }, Health{ 5.f });
        debugAssertion(w.get<Fixed>(e).value == 4 && w.get<Health>(e).h == 5.f);
        debugAssertion(w.get<Position>(e).x == 1.f);
        debugAssertion(Fixed::alive == alive_before + 2);

        // A new Fixed in an entity without it is just constructed
        const Swelter::Entity other = w.create(Position{});
        w.add(other, Fixed{ 6 });
        debugAssertion(w.get<Fixed>(other).value == 6);
        debugAssertion(Fixed::alive == alive_before + 3);

        // Moving between archetypes still works with a non assignable type
        w.remove<Position>(e);
        debugAssertion(w.get<Fixed>(e).value == 4);
        debugAssertion(Fixed::alive == alive_before + 3);
    }
    // The world destructor destroys the components still alive, and f is out of scope
    debugAssertion(Fixed::alive == alive_before);
}

// MP::Filter: keeps the data terms in their order, with their cv-qualifiers, and drops With/Without
void testFilter()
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
void testBaseT()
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

#ifdef HS_DEBUG_MODE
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
#endif

// Query: data terms and access modes. T is a write, const T a read, With/Without neither
void testQueryAccessModes()
{
    using MP::With;
    using MP::Without;
    using Swelter::CmpRegistry;

    Swelter::World w;

    auto q = w.query<Position, const Health, With<TPlayer>, Without<Name>>();
    compileTimeAssertion(MP::is_same_v<decltype(q)::Data_t, MP::Typelist<Position, const Health>>);

    debugAssertion(q.getWrites().count() == 1 && q.getWrites().test(CmpRegistry::id<Position>()));
    debugAssertion(q.getReads().count() == 1 && q.getReads().test(CmpRegistry::id<Health>()));
    debugAssertion(!q.getReads().test(CmpRegistry::id<TPlayer>()) && !q.getWrites().test(CmpRegistry::id<TPlayer>()));
    debugAssertion(!q.getReads().test(CmpRegistry::id<Name>()) && !q.getWrites().test(CmpRegistry::id<Name>()));

    // Only reads
    auto q_read = w.query<const Position, const Health>();
    debugAssertion(q_read.getWrites().none() && q_read.getReads().count() == 2);

    // Only filters: no data and no access
    auto q_filter = w.query<With<TPlayer>, Without<Name>>();
    compileTimeAssertion(MP::is_same_v<decltype(q_filter)::Data_t, MP::Typelist<>>);
    debugAssertion(q_filter.getReads().none() && q_filter.getWrites().none());
}

// Query: required terms, With and Without against several archetypes
void testQueryMatch()
{
#ifdef HS_DEBUG_MODE
    using MP::With;
    using MP::Without;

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
    debugAssertion(w.debugArchetypeCount() == 6);

    // One required term: every archetype with Position, even if it has more components
    {
        auto q = w.query<Position>();
        debugAssertion(q.debugMatchedCount() == 4);
        debugAssertion(matchedIndex(q, w, a_p) != SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_ph) != SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_pht) != SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_phn) != SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_h) == SIZE_MAX);
        debugAssertion(matchedIndex(q, w, root) == SIZE_MAX);
    }

    // Several required terms
    {
        auto q = w.query<Position, const Health>();
        debugAssertion(q.debugMatchedCount() == 3);
        debugAssertion(matchedIndex(q, w, a_p) == SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_h) == SIZE_MAX);
    }

    // With: required tag
    {
        auto q = w.query<Position, With<TPlayer>>();
        debugAssertion(q.debugMatchedCount() == 1);
        debugAssertion(matchedIndex(q, w, a_pht) == 0);
    }

    // Without: excludes the archetypes that have it
    {
        auto q = w.query<Position, Without<Name>>();
        debugAssertion(q.debugMatchedCount() == 3);
        debugAssertion(matchedIndex(q, w, a_phn) == SIZE_MAX);
    }

    // Everything at once
    {
        auto q = w.query<const Position, Health, With<TPlayer>, Without<Name>>();
        debugAssertion(q.debugMatchedCount() == 1);
        debugAssertion(matchedIndex(q, w, a_pht) == 0);
    }

    // With of a component that is not a tag: required without data
    {
        auto q = w.query<With<Position>, Health>();
        debugAssertion(q.debugMatchedCount() == 3);
        debugAssertion(matchedIndex(q, w, a_h) == SIZE_MAX);
    }

    // Only Without: the root matches too
    {
        auto q = w.query<Without<Name>>();
        debugAssertion(q.debugMatchedCount() == 5);
        debugAssertion(matchedIndex(q, w, root) != SIZE_MAX);
        debugAssertion(matchedIndex(q, w, a_phn) == SIZE_MAX);
    }

    // No archetype matches
    {
        auto q = w.query<Position, With<Name>, Without<Health>>();
        debugAssertion(q.debugMatchedCount() == 0);
    }
#endif
}

// Query: each data term gets its own column, in the order of the query and not of the IDs
void testQueryColumns()
{
#ifdef HS_DEBUG_MODE
    using MP::With;

    Swelter::World w;
    const Swelter::Entity e0 = w.create(Position{ 1.f, 2.f }, Health{ 3.f }, Name{ "x" }, TPlayer{});
    const Swelter::Entity e1 = w.create(Position{ 4.f, 5.f }, Health{ 6.f }, Name{ "y" }, TPlayer{});
    const Swelter::ArchetypeId_t id = w.debugArchetypeOf(e0);
    const Swelter::Archetype& arch = w.debugArchetype(id);

    auto q_hp = w.query<Health, Position>();
    auto q_ph = w.query<Position, Health>();
    const std::size_t i_hp = matchedIndex(q_hp, w, id);
    const std::size_t i_ph = matchedIndex(q_ph, w, id);
    debugAssertion(i_hp != SIZE_MAX && i_ph != SIZE_MAX);

    // The same two columns, in opposite order: one of the two queries is in the reverse order of the IDs
    debugAssertion(q_hp.debugColumn(i_hp, 0) == q_ph.debugColumn(i_ph, 1));
    debugAssertion(q_hp.debugColumn(i_hp, 1) == q_ph.debugColumn(i_ph, 0));
    debugAssertion(q_hp.debugColumn(i_hp, 0) != q_hp.debugColumn(i_hp, 1));

    // The columns point to the right data: row 0 is e0 and row 1 is e1
    {
        const auto* hp = static_cast<const Health*>(arch.getColumn(0, q_hp.debugColumn(i_hp, 0)));
        const auto* pos = static_cast<const Position*>(arch.getColumn(0, q_hp.debugColumn(i_hp, 1)));
        debugAssertion(hp == &w.get<Health>(e0) && pos == &w.get<Position>(e0));
        debugAssertion(hp[1].h == 6.f && pos[1].x == 4.f && pos[1].y == 5.f);
        debugAssertion(&hp[1] == &w.get<Health>(e1));
    }

    // Tags in the middle don't take a slot: Name is term 0 and Health is term 1
    {
        auto q = w.query<Name, With<TPlayer>, const Health>();
        const std::size_t i = matchedIndex(q, w, id);
        debugAssertion(i != SIZE_MAX);

        const auto* name = static_cast<const Name*>(arch.getColumn(0, q.debugColumn(i, 0)));
        const auto* hp = static_cast<const Health*>(arch.getColumn(0, q.debugColumn(i, 1)));
        debugAssertion(name == &w.get<Name>(e0) && name[1].s == "y");
        debugAssertion(hp == &w.get<Health>(e0));
    }

    // The same query in another archetype resolves other columns
    {
        const Swelter::Entity e2 = w.create(Health{ 7.f }, Position{ 8.f, 9.f });
        auto q = w.query<Health, Position>();
        const Swelter::ArchetypeId_t id2 = w.debugArchetypeOf(e2);
        const Swelter::Archetype& arch2 = w.debugArchetype(id2);
        const std::size_t i = matchedIndex(q, w, id2);
        debugAssertion(i != SIZE_MAX && q.debugMatchedCount() == 2);

        const auto* hp = static_cast<const Health*>(arch2.getColumn(0, q.debugColumn(i, 0)));
        const auto* pos = static_cast<const Position*>(arch2.getColumn(0, q.debugColumn(i, 1)));
        debugAssertion(hp == &w.get<Health>(e2) && hp->h == 7.f);
        debugAssertion(pos == &w.get<Position>(e2) && pos->x == 8.f);
    }
#endif
}

// Query: the cache only looks at the archetypes created since the last update
void testQueryIncremental()
{
#ifdef HS_DEBUG_MODE
    using MP::With;

    Swelter::World w;

    // Created before any archetype that matches
    auto q = w.query<Position, With<TPlayer>>();
    debugAssertion(q.debugMatchedCount() == 0);

    // A new matching archetype is not seen until the next update
    const Swelter::Entity a = w.create(Position{}, TPlayer{});
    debugAssertion(q.debugMatchedCount() == 0);
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 1);
    debugAssertion(matchedIndex(q, w, w.debugArchetypeOf(a)) == 0);

    // Updating again without new archetypes adds nothing
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 1);

    // A new archetype that doesn't match
    w.create(Position{});
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 1);

    // A second matching one is added after the first
    const Swelter::Entity b = w.create(Position{}, Health{}, TPlayer{});
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 2);
    debugAssertion(matchedIndex(q, w, w.debugArchetypeOf(b)) == 1);

    // More entities in archetypes that already exist: nothing new
    w.create(Position{}, TPlayer{});
    w.add(a, Health{});
    debugAssertion(w.debugArchetypeOf(a) == w.debugArchetypeOf(b));
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 2);

    // Archetypes created by add and remove are found too
    w.add(a, Name{ "n" });
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 3);
    debugAssertion(matchedIndex(q, w, w.debugArchetypeOf(a)) == 2);

    w.remove<TPlayer>(a);
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 3);

    // Archetypes are never deleted: the cache keeps them even when they are empty
    w.destroy(a);
    w.destroy(b);
    q.debugUpdate();
    debugAssertion(q.debugMatchedCount() == 3);

    // A query created later sees every archetype at once, in the same order
    auto q_late = w.query<Position, With<TPlayer>>();
    debugAssertion(q_late.debugMatchedCount() == 3);
    for (std::size_t i{}; i < 3; ++i)
    {
        debugAssertion(&q_late.debugMatchedArchetype(i) == &q.debugMatchedArchetype(i));
    }
#endif
}

// Query::eachChunk: one call per non-empty chunk, with the entities and one span per data term in the order of the query
void testQueryEachChunk()
{
    using MP::With;
    using MP::Without;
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
        q.eachChunk([&](std::span<const Entity> es, [[maybe_unused]] std::span<Position> pos, [[maybe_unused]] std::span<Health> hp) {
            debugAssertion(!es.empty() && pos.size() == es.size() && hp.size() == es.size());
            visited += es.size();
            ++calls;
            });
        debugAssertion(visited == 3 && calls == 1);
    }

    // Span types: T gives span<T>, const T gives span<const T>, and the order is the one of the query
    {
        Swelter::World w;
        w.create(Position{}, Health{}, TPlayer{});

        auto q = w.query<const Health, With<TPlayer>, Position>();
        std::size_t calls{ 0 };
        q.eachChunk([&](auto es, auto hp, auto pos) {
            compileTimeAssertion(std::is_same_v<decltype(es), std::span<const Entity>>);
            compileTimeAssertion(std::is_same_v<decltype(hp), std::span<const Health>>);
            compileTimeAssertion(std::is_same_v<decltype(pos), std::span<Position>>);
            ++calls;
            });
        debugAssertion(calls == 1);
    }

    // Row i of every span belongs to entity es[i], also when the query order is the reverse of the IDs
    {
        Swelter::World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ static_cast<float>(100 + i) });
        }

        auto check = [&](std::span<const Entity> es, [[maybe_unused]] std::span<Health> hp, [[maybe_unused]] std::span<Position> pos) {
            for (std::size_t i{}; i < es.size(); ++i)
            {
                debugAssertion(&hp[i] == &w.get<Health>(es[i]));
                debugAssertion(&pos[i] == &w.get<Position>(es[i]));
                debugAssertion(hp[i].h == pos[i].x + 100.f);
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
        [[maybe_unused]] const Entity a = w.create(Position{ 1.f, 1.f }, Health{ 10.f });
        [[maybe_unused]] const Entity b = w.create(Position{ 2.f, 2.f }, Health{ 20.f });

        auto q = w.query<Position, const Health>();
        q.eachChunk([](std::span<const Entity> es, std::span<Position> pos, std::span<const Health> hp) {
            for (std::size_t i{}; i < es.size(); ++i)
            {
                pos[i].x += hp[i].h;
            }
            });
        debugAssertion(w.get<Position>(a).x == 11.f && w.get<Position>(a).y == 1.f);
        debugAssertion(w.get<Position>(b).x == 22.f && w.get<Health>(b).h == 20.f);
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
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>, [[maybe_unused]] std::span<const Health> hp) {
            ++calls;
            for (std::size_t i{}; i < es.size(); ++i)
            {
                if (es[i].index >= seen.size()) seen.resize(es[i].index + 1, 0);
                ++seen[es[i].index];
                debugAssertion(hp[i].h == 1.f);
            }
            });

        // 3000 entities don't fit in one chunk, so there are more calls than archetypes
        debugAssertion(calls > 3);
        for ([[maybe_unused]] const Entity e : matching)
        {
            debugAssertion(e.index < seen.size() && seen[e.index] == 1);
        }
        [[maybe_unused]] std::size_t total{ 0 };
        for (const int s : seen) total += static_cast<std::size_t>(s);
        debugAssertion(total == N_PH + N_PHT + N_PHN);

        // With a Without, the excluded archetype is skipped
        std::size_t visited{ 0 };
        auto q_without = w.query<const Position, Without<TPlayer>>();
        q_without.eachChunk([&](std::span<const Entity> es, std::span<const Position>) { visited += es.size(); });
        debugAssertion(visited == N_PH + N_PHN + N_P);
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
        debugAssertion(calls == 0);
#ifdef HS_DEBUG_MODE
        // The archetypes are still in the cache, they are only skipped
        debugAssertion(q.debugMatchedCount() == 2);
#endif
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
        debugAssertion(visited == 2);
    }

    // A query created before the entities sees them: eachChunk updates the cache first
    {
        Swelter::World w;
        auto q = w.query<Position>();
        w.create(Position{});
        w.create(Position{}, Health{});

        std::size_t visited{ 0 };
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>) { visited += es.size(); });
        debugAssertion(visited == 2);

        // And running it again visits the same entities, not twice as many
        visited = 0;
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>) { visited += es.size(); });
        debugAssertion(visited == 2);
    }
}

// Query::each: one call per entity with references to its components, with or without the entity first
void testQueryEach()
{
    using MP::With;
    using MP::Without;
    using Swelter::Entity;

    // Without entity: writes through the references are seen later with get
    {
        Swelter::World w;
        [[maybe_unused]] const Entity a = w.create(Position{ 1.f, 1.f }, Health{ 10.f });
        [[maybe_unused]] const Entity b = w.create(Position{ 2.f, 2.f }, Health{ 20.f });

        auto q = w.query<Position, const Health>();
        std::size_t calls{ 0 };
        q.each([&](Position& p, const Health& h) {
            p.x += h.h;
            ++calls;
            });
        debugAssertion(calls == 2);
        debugAssertion(w.get<Position>(a).x == 11.f && w.get<Position>(a).y == 1.f);
        debugAssertion(w.get<Position>(b).x == 22.f && w.get<Health>(b).h == 20.f);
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
        q.each([&]([[maybe_unused]] Entity e, [[maybe_unused]] Position& p, [[maybe_unused]] const Health& h) {
            debugAssertion(&p == &w.get<Position>(e) && &h == &w.get<Health>(e));
            debugAssertion(h.h == p.x + 100.f);
            ++calls;
            });
        debugAssertion(calls == 10);

        calls = 0;
        q.each([&]([[maybe_unused]] const Entity& e, [[maybe_unused]] Position& p, const Health&) {
            debugAssertion(&p == &w.get<Position>(e));
            ++calls;
            });
        debugAssertion(calls == 10);
    }

    // The arguments follow the order of the query, also when it is the reverse of the IDs
    {
        Swelter::World w;
        for (int i{}; i < 10; ++i)
        {
            w.create(Position{ static_cast<float>(i), 0.f }, Health{ static_cast<float>(100 + i) });
        }

        auto q_hp = w.query<Health, Position>();
        q_hp.each([&]([[maybe_unused]] Entity e, [[maybe_unused]] Health& h, [[maybe_unused]] Position& p) {
            debugAssertion(&h == &w.get<Health>(e) && &p == &w.get<Position>(e));
            debugAssertion(h.h == p.x + 100.f);
            });

        auto q_ph = w.query<Position, Health>();
        q_ph.each([&]([[maybe_unused]] Entity e, [[maybe_unused]] Position& p, [[maybe_unused]] Health& h) {
            debugAssertion(&h == &w.get<Health>(e) && &p == &w.get<Position>(e));
            });
    }

    // Reference types: T gives T&, const T gives const T&, and With adds no argument
    {
        Swelter::World w;
        w.create(Position{}, Health{}, TPlayer{});

        auto q = w.query<const Health, With<TPlayer>, Position>();
        std::size_t calls{ 0 };
        q.each([&](auto& h, auto& p) {
            compileTimeAssertion(std::is_same_v<decltype(h), const Health&>);
            compileTimeAssertion(std::is_same_v<decltype(p), Position&>);
            ++calls;
            });
        debugAssertion(calls == 1);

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
        q.each([&](Entity e, Position&, [[maybe_unused]] const Health& h) {
            if (e.index >= seen.size()) seen.resize(e.index + 1, 0);
            ++seen[e.index];
            debugAssertion(h.h == 1.f);
            });
        for ([[maybe_unused]] const Entity e : matching)
        {
            debugAssertion(e.index < seen.size() && seen[e.index] == 1);
        }

        // Same count as eachChunk and as each without entity
        std::size_t by_each{ 0 };
        std::size_t by_chunk{ 0 };
        q.each([&](Position&, const Health&) { ++by_each; });
        q.eachChunk([&](std::span<const Entity> es, std::span<Position>, std::span<const Health>) { by_chunk += es.size(); });
        debugAssertion(by_each == N_PH + N_PHT + N_PHN && by_chunk == by_each);

        // With a Without
        std::size_t visited{ 0 };
        auto q_without = w.query<const Position, Without<TPlayer>>();
        q_without.each([&](const Position&) { ++visited; });
        debugAssertion(visited == N_PH + N_PHN + N_P);
    }

    // Only filters: the function takes only the entity, or nothing
    {
        Swelter::World w;
        [[maybe_unused]] const Entity a = w.create(Position{}, TPlayer{});
        [[maybe_unused]] const Entity b = w.create(Health{}, TPlayer{});
        w.create(Position{});

        auto q = w.query<With<TPlayer>>();
        std::size_t with_entity{ 0 };
        q.each([&]([[maybe_unused]] Entity e) {
            debugAssertion(e == a || e == b);
            ++with_entity;
            });
        debugAssertion(with_entity == 2);

        std::size_t without_entity{ 0 };
        q.each([&]() { ++without_entity; });
        debugAssertion(without_entity == 2);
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
        debugAssertion(calls == 1);
    }


}

void testQueryTerms()
{
    Swelter::World w;
    // Swelter::Query<> q(w);
    // Swelter::Query<Position, Position> q(w); 
    // Swelter::Query<Position, const Position> q(w);
    // Swelter::Query<Position, MP::Without<Position>> q(w);
    // Swelter::Query<Position&> q(w);
    // Swelter::Query<TPlayer> q(w);
    // Swelter::Query<NonMove> q(w);
}

// Only used by testQueryEdgeCases, so its ID is registered by the query itself
struct NeverUsed
{
    int v;
};

// Query: entities without components, With/Without of const types and Without of an unregistered component
void testQueryEdgeCases()
{
    using MP::With;
    using MP::Without;
    using Swelter::Entity;

    // Entities without components live in the root, and a query with only Without visits them
    {
        Swelter::World w;
        [[maybe_unused]] const Entity a = w.create();
        [[maybe_unused]] const Entity b = w.create();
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
        debugAssertion(visited == 3 && roots == 2);

        // The root is skipped once it is empty
        w.destroy(a);
        w.destroy(b);
        visited = 0;
        q.each([&](Entity) { ++visited; });
        debugAssertion(visited == 1);
    }

    // With<const T> and Without<const T> match the same archetypes as With<T> and Without<T>
    {
        Swelter::World w;
        w.create(Position{}, TPlayer{});
        w.create(Position{}, Health{});
        w.create(Position{});

        [[maybe_unused]] auto count = [](auto& q) {
            std::size_t n{ 0 };
            q.each([&](const Position&) { ++n; });
            return n;
            };

        auto q_with = w.query<const Position, With<TPlayer>>();
        auto q_with_c = w.query<const Position, With<const TPlayer>>();
        auto q_without = w.query<const Position, Without<Health>>();
        auto q_without_c = w.query<const Position, Without<const Health>>();
        debugAssertion(count(q_with) == 1 && count(q_with_c) == 1);
        debugAssertion(count(q_without) == 2 && count(q_without_c) == 2);
#ifdef HS_DEBUG_MODE
        debugAssertion(q_with.debugMatchedCount() == q_with_c.debugMatchedCount());
        debugAssertion(q_without.debugMatchedCount() == q_without_c.debugMatchedCount());
#endif
    }

    // Without of a component nobody has used: the query registers it and matches everything else
    {
        Swelter::World w;
        w.create(Position{});
        w.create(Position{}, Health{});

        [[maybe_unused]] const std::size_t registered = Swelter::CmpRegistry::count();
        auto q = w.query<Position, Without<NeverUsed>>();
        debugAssertion(Swelter::CmpRegistry::count() == registered + 1);

        std::size_t visited{ 0 };
        q.each([&](Position&) { ++visited; });
        debugAssertion(visited == 2);

        // And an entity that does have it is excluded from then on
        w.create(Position{}, NeverUsed{ 1 });
        visited = 0;
        q.each([&](Position&) { ++visited; });
        debugAssertion(visited == 2);

        // A query that requires it only sees that one
        auto q_req = w.query<const NeverUsed>();
        std::size_t req{ 0 };
        q_req.each([&]([[maybe_unused]] const NeverUsed& n) { debugAssertion(n.v == 1); ++req; });
        debugAssertion(req == 1);
    }
}

// CommandArena: aligned memory from blocks that never move, reused after clear
void testCommandArena()
{
#ifdef HS_DEBUG_MODE
    using Swelter::detail::CommandArena;
    using Swelter::detail::BLOCK_SIZE;
    using Swelter::detail::BLOCK_ALIGN;

    auto addr = [](const void* p) { return reinterpret_cast<std::uintptr_t>(p); };

    // A new arena takes no memory: the first block comes with the first allocation
    {
        CommandArena arena;
        debugAssertion(arena.debugBlockCount() == 0);
        arena.clear();
        debugAssertion(arena.debugBlockCount() == 0);

        [[maybe_unused]] void* p = arena.allocate(8, 8);
        debugAssertion(arena.debugBlockCount() == 1 && addr(p) % BLOCK_ALIGN == 0);
    }

    // Alignment: every power of two up to BLOCK_ALIGN, mixed with odd sizes so the cursor is never aligned by chance
    {
        CommandArena arena;
        for (std::size_t align{ 1 }; align <= BLOCK_ALIGN; align *= 2)
        {
            [[maybe_unused]] void* odd = arena.allocate(3, 1);
            [[maybe_unused]] void* p = arena.allocate(5, align);
            debugAssertion(addr(p) % align == 0);
            debugAssertion(addr(p) >= addr(odd) + 3);
        }
        debugAssertion(arena.debugBlockCount() == 1);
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
            debugAssertion(ranges[i - 1].end <= ranges[i].begin);
        }
    }

    // Exact fit: a value of BLOCK_SIZE fills the first block, and the next one goes to a new block
    {
        CommandArena arena;
        [[maybe_unused]] void* full = arena.allocate(BLOCK_SIZE, BLOCK_ALIGN);
        debugAssertion(arena.debugBlockCount() == 1);
        [[maybe_unused]] void* next = arena.allocate(1, 1);
        debugAssertion(arena.debugBlockCount() == 2);
        debugAssertion(addr(next) % BLOCK_ALIGN == 0);
        debugAssertion(addr(next) < addr(full) || addr(next) >= addr(full) + BLOCK_SIZE);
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
        debugAssertion(values.size() > 2 * (BLOCK_SIZE / SIZE));
        for (std::size_t i{}; i < values.size(); ++i)
        {
            for (std::size_t b{}; b < SIZE; ++b)
            {
                debugAssertion(values[i][b] == static_cast<std::byte>(i % 256));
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
        [[maybe_unused]] const std::size_t blocks = arena.debugBlockCount();
        debugAssertion(blocks > 1);

        for (int frame{}; frame < 3; ++frame)
        {
            arena.clear();
            [[maybe_unused]] const std::vector<void*> again = run();
            debugAssertion(again == first);
            debugAssertion(arena.debugBlockCount() == blocks);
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
        debugAssertion(*small == "hola" && *large == longName(7));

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
        debugAssertion(b.debugBlockCount() == 1 && *p == 42);
        [[maybe_unused]] void* q = b.allocate(sizeof(int), alignof(int));
        debugAssertion(addr(q) == addr(p) + sizeof(int));

        CommandArena c;
        c = std::move(b);
        debugAssertion(c.debugBlockCount() == 1 && *p == 42);
    }

    // A moved-from arena is like a new one and can be used again, even if it was past its first block
    {
        CommandArena a;
        while (a.debugBlockCount() < 3)
        {
            a.allocate(512, 8);
        }
        CommandArena b = std::move(a);
        debugAssertion(b.debugBlockCount() == 3);

        debugAssertion(a.debugBlockCount() == 0);
        [[maybe_unused]] void* p = a.allocate(16, 16);
        debugAssertion(a.debugBlockCount() == 1);
        [[maybe_unused]] void* q = a.allocate(16, 16);
        debugAssertion(addr(q) == addr(p) + 16);
    }
#endif
}

// CommandBuffer: each operation on its own. Nothing changes in the world until apply()
void testCommandBufferOperations()
{
    using Swelter::Entity;

    // create: the id is reserved at once, the entity gets its row in apply()
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        [[maybe_unused]] const Entity e = cb.create(Position{ 1.f, 2.f }, Health{ 3.f });
        debugAssertion(w.valid(e) && !w.isLive(e));

        cb.apply();
        debugAssertion(w.valid(e) && w.isLive(e));
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        debugAssertion(w.get<Health>(e).h == 3.f);
        debugAssertion(w.has<Position>(e) && w.has<Health>(e) && !w.has<Name>(e));
    }

    // create: lvalues are copied, non trivial components and tags work, no components means the root archetype
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        Position p{ 5.f, 6.f };
        [[maybe_unused]] const Entity e_lvalue = cb.create(p);
        [[maybe_unused]] const Entity e_name = cb.create(Name{ longName(1) });
        [[maybe_unused]] const Entity e_tag = cb.create(Position{}, TPlayer{});
        [[maybe_unused]] const Entity e_empty = cb.create();
        cb.apply();

        debugAssertion(w.get<Position>(e_lvalue).x == 5.f && w.get<Position>(e_lvalue).y == 6.f && p.x == 5.f);
        debugAssertion(w.get<Name>(e_name).s == longName(1));
        debugAssertion(w.has<TPlayer>(e_tag) && w.has<Position>(e_tag));
        debugAssertion(w.isLive(e_empty) && !w.has<Position>(e_empty));
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e_empty) == 0);
#endif
    }

#ifdef HS_DEBUG_MODE
    // create with several components goes straight to the final archetype: no intermediate ones
    // and the order of the arguments doesn't matter
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const auto archetypes_before = w.debugArchetypeCount();
        const Entity e = cb.create(Position{}, Health{}, Name{ longName(1) });
        cb.apply();
        debugAssertion(w.debugArchetypeCount() == archetypes_before + 1);

        const Entity e_swapped = cb.create(Name{ longName(2) }, Position{}, Health{});
        cb.apply();
        debugAssertion(w.debugArchetypeCount() == archetypes_before + 1);
        debugAssertion(w.debugArchetypeOf(e_swapped) == w.debugArchetypeOf(e));
    }
#endif

    // destroy: the entity lives until apply()
    {
        [[maybe_unused]] const int alive_before = Tracked::alive;
        {
            Swelter::World w;
            const Entity e = w.create(Position{}, Tracked{ 1 });
            [[maybe_unused]] const Entity other = w.create(Position{}, Tracked{ 2 });
            Swelter::CommandBuffer cb(w);

            cb.destroy(e);
            debugAssertion(w.valid(e));
            debugAssertion(Tracked::alive == alive_before + 2);

            cb.apply();
            debugAssertion(!w.valid(e) && w.valid(other));
            debugAssertion(Tracked::alive == alive_before + 1);
            debugAssertion(w.get<Tracked>(other).value == 2);       // the last row filled the hole
        }
        debugAssertion(Tracked::alive == alive_before);
    }

    // remove: the component stays until apply(), the others keep their values
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f }, Health{ 3.f }, Name{ longName(1) });
        Swelter::CommandBuffer cb(w);

        cb.remove<Health>(e);
        debugAssertion(w.has<Health>(e));

        cb.apply();
        debugAssertion(!w.has<Health>(e));
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
        debugAssertion(w.get<Name>(e).s == longName(1));

        // Several at once: one move
        cb.remove<Position, Name>(e);
        cb.apply();
        debugAssertion(!w.has<Position>(e) && !w.has<Name>(e));
    }

    // Tags: no data is stored, but has() sees them
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 4.f, 4.f });
        Swelter::CommandBuffer cb(w);

        cb.add(e, TPlayer{});
        debugAssertion(!w.has<TPlayer>(e));
        cb.apply();
        debugAssertion(w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);

        cb.remove<TPlayer>(e);
        cb.apply();
        debugAssertion(!w.has<TPlayer>(e) && w.get<Position>(e).x == 4.f);
    }
}

// CommandBuffer: add. The value waits in the arena and is moved into the world in apply()
void testCommandBufferAdd()
{
    using Swelter::Entity;

    // Components the entity doesn't have: they are constructed, the others keep their values
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        Swelter::CommandBuffer cb(w);

        cb.add(e, Health{ 5.f }, Name{ longName(7) });
        debugAssertion(!w.has<Health>(e) && !w.has<Name>(e));

        cb.apply();
        debugAssertion(w.get<Health>(e).h == 5.f && w.get<Name>(e).s == longName(7));
        debugAssertion(w.get<Position>(e).x == 1.f && w.get<Position>(e).y == 2.f);
    }

    // A component the entity already has: its value is replaced
    {
        Swelter::World w;
        const Entity e = w.create(Position{}, Name{ longName(1) });
        Swelter::CommandBuffer cb(w);

        cb.add(e, Name{ longName(2) });
        debugAssertion(w.get<Name>(e).s == longName(1));

        cb.apply();
        debugAssertion(w.get<Name>(e).s == longName(2));
    }

    [[maybe_unused]] const int alive_before = Tracked::alive;

    // Overlapping bundle: Tracked is assigned, Health is constructed, Position keeps its value
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f }, Tracked{ 1 });
        Swelter::CommandBuffer cb(w);
        debugAssertion(Tracked::alive == alive_before + 1);

        cb.add(e, Tracked{ 2 }, Health{ 5.f });
        debugAssertion(Tracked::alive == alive_before + 2);     // the new value waits in the buffer

        cb.apply();
        debugAssertion(Tracked::alive == alive_before + 1);     // moved into the world, the one in the buffer is destroyed
        debugAssertion(w.get<Tracked>(e).value == 2 && w.get<Health>(e).h == 5.f);
        debugAssertion(w.get<Position>(e).x == 1.f);
    }
    debugAssertion(Tracked::alive == alive_before);

    // Non assignable component: rebuilt in place
    {
        [[maybe_unused]] const int fixed_before = Fixed::alive;
        {
            Swelter::World w;
            const Entity e = w.create(Position{}, Fixed{ 1 });
            Swelter::CommandBuffer cb(w);

            cb.add(e, Fixed{ 2 });
            debugAssertion(Fixed::alive == fixed_before + 2);

            cb.apply();
            debugAssertion(w.get<Fixed>(e).value == 2);
            debugAssertion(Fixed::alive == fixed_before + 1);
        }
        debugAssertion(Fixed::alive == fixed_before);
    }

    // Every component of the bundle already exists: values replaced, the entity stays where it is
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 1.f }, Health{ 1.f });
#ifdef HS_DEBUG_MODE
        const Swelter::ArchetypeId_t arch = w.debugArchetypeOf(e);
#endif
        Swelter::CommandBuffer cb(w);

        cb.add(e, Health{ 9.f }, Position{ 8.f, 7.f });
        cb.apply();
#ifdef HS_DEBUG_MODE
        debugAssertion(w.debugArchetypeOf(e) == arch);
#endif
        debugAssertion(w.get<Health>(e).h == 9.f);
        debugAssertion(w.get<Position>(e).x == 8.f && w.get<Position>(e).y == 7.f);
    }

    // lvalues are copied, the originals are untouched
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer cb(w);

        const Health h{ 3.f };
        cb.add(e, h);
        cb.apply();
        debugAssertion(w.get<Health>(e).h == 3.f && h.h == 3.f);
    }
}

// CommandBuffer: the commands are applied in the order they were recorded
void testCommandBufferOrder()
{
    using Swelter::Entity;

    [[maybe_unused]] const int alive_before = Tracked::alive;

    // Commands on an entity created in the same buffer
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{ 1.f, 1.f });
        cb.add(e, Health{ 2.f });
        cb.add(e, Health{ 3.f });         // the last one wins
        cb.remove<Position>(e);
        cb.apply();

        debugAssertion(w.isLive(e) && w.has<Health>(e) && !w.has<Position>(e));
        debugAssertion(w.get<Health>(e).h == 3.f);
    }

    // add then remove of the same component, with a value that owns memory
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer cb(w);

        cb.add(e, Name{ longName(1) });
        cb.remove<Name>(e);
        cb.apply();
        debugAssertion(!w.has<Name>(e));
    }

    // create then destroy in the same buffer
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{}, Tracked{ 1 });
        cb.destroy(e);
        cb.apply();
        debugAssertion(!w.valid(e));
        debugAssertion(Tracked::alive == alive_before);
    }

    // Commands on an entity destroyed before: ignored, and their values are still destroyed (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{}, Tracked{ 1 });
        Swelter::CommandBuffer cb(w);

        cb.destroy(e);
        cb.add(e, Tracked{ 2 });
        cb.add(e, Name{ longName(1) });
        debugAssertion(Tracked::alive == alive_before + 2);

        cb.apply();
        debugAssertion(!w.valid(e));
        debugAssertion(Tracked::alive == alive_before);
    }

    // Several commands destroy the same entity, as when two hits kill it in the same frame
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        [[maybe_unused]] const Entity other = w.create(Position{ 9.f, 9.f });
        Swelter::CommandBuffer cb(w);

        cb.destroy(e);
        cb.destroy(e);
        cb.apply();
        debugAssertion(!w.valid(e) && w.valid(other) && w.get<Position>(other).x == 9.f);
    }

    // Removing a component the entity doesn't have changes nothing (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        Swelter::CommandBuffer cb(w);

        cb.remove<Health>(e);
        cb.apply();
        debugAssertion(w.isLive(e) && w.get<Position>(e).x == 1.f && !w.has<Health>(e));
    }

    // A reserved entity destroyed directly before apply(): create is ignored and its values destroyed (this prints a warning)
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);

        const Entity e = cb.create(Position{}, Tracked{ 1 }, Name{ longName(1) });
        w.destroy(e);
        debugAssertion(!w.valid(e));
        debugAssertion(Tracked::alive == alive_before + 1);     // the value still waits in the buffer

        cb.apply();
        debugAssertion(!w.valid(e));
        debugAssertion(Tracked::alive == alive_before);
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
        debugAssertion(Tracked::alive == alive_before);

        // The index is in the free list only once: two new entities get different indices
        [[maybe_unused]] const Entity a = w.create();
        [[maybe_unused]] const Entity b = w.create();
        debugAssertion(a.index == e.index && a.generation == e.generation + 1);
        debugAssertion(b.index != a.index);
    }

    debugAssertion(Tracked::alive == alive_before);
}

// CommandBuffer: lifetime of the buffer and of the values it holds, and the reason it exists
void testCommandBufferLifetime()
{
    using Swelter::Entity;

    [[maybe_unused]] const int alive_before = Tracked::alive;

    // Discarded without apply: the pending values are destroyed and the entity is untouched (may print a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{ 1.f, 2.f });
        {
            Swelter::CommandBuffer cb(w);
            cb.add(e, Tracked{ 1 });
            cb.add(e, Name{ longName(1) });
            debugAssertion(Tracked::alive == alive_before + 1);
        }
        debugAssertion(Tracked::alive == alive_before);
        debugAssertion(!w.has<Tracked>(e) && !w.has<Name>(e) && w.get<Position>(e).x == 1.f);
    }

    // Discarded without apply: the ids reserved by create are released and reused
    {
        Swelter::World w;
        Entity reserved = Swelter::NULL_ENTITY;
        {
            Swelter::CommandBuffer cb(w);
            reserved = cb.create(Position{}, Tracked{ 1 });
            debugAssertion(w.valid(reserved));
            debugAssertion(Tracked::alive == alive_before + 1);
        }
        debugAssertion(!w.valid(reserved));
        debugAssertion(Tracked::alive == alive_before);

        [[maybe_unused]] const Entity reused = w.create();
        debugAssertion(reused.index == reserved.index && reused.generation == reserved.generation + 1);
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
        debugAssertion(w.valid(e) && w.isLive(e));
        debugAssertion(Tracked::alive == alive_before + 1);
        debugAssertion(w.get<Name>(e).s == longName(1));
    }
    debugAssertion(Tracked::alive == alive_before);

    // The same buffer is reused frame after frame
    {
        Swelter::World w;
        Swelter::CommandBuffer cb(w);
        for (int frame{}; frame < 5; ++frame)
        {
            const Entity e = cb.create(Position{ static_cast<float>(frame), 0.f }, Name{ longName(static_cast<std::size_t>(frame)) }, Tracked{ frame });
            cb.apply();
            debugAssertion(w.get<Position>(e).x == static_cast<float>(frame));
            debugAssertion(w.get<Name>(e).s == longName(static_cast<std::size_t>(frame)));
            debugAssertion(Tracked::alive == alive_before + 1);

            cb.destroy(e);
            cb.apply();
            debugAssertion(!w.valid(e));
            debugAssertion(Tracked::alive == alive_before);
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
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
        }

        // The same with add, over entities in several chunks
        for (std::size_t i{}; i < count; ++i)
        {
            cb.add(es[i], Health{ static_cast<float>(i) }, Name{ longName(i + 1) });
        }
        cb.apply();

        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(w.get<Health>(es[i]).h == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i + 1));
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
        }
    }
    debugAssertion(Tracked::alive == alive_before);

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
        debugAssertion(visited == count);                    // every entity is visited exactly once

        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(w.valid(es[i]));                  // nothing is destroyed during the iteration
        }

        cb.apply();
        for (std::size_t i{}; i < count; ++i)
        {
            const bool kept = i % 3 != 0;
            debugAssertion(w.valid(es[i]) == kept);
            if (!kept) continue;
            debugAssertion(w.get<Position>(es[i]).x == static_cast<float>(i));
            debugAssertion(w.get<Name>(es[i]).s == longName(i));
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
        debugAssertion(spawned.size() == count);

        cb.apply();
        for (std::size_t i{}; i < count; ++i)
        {
            debugAssertion(w.get<Health>(es[i]).h == static_cast<float>(i));
            debugAssertion(w.isLive(spawned[i]) && w.get<Position>(spawned[i]).y == 1.f);
        }
    }
}

// CommandBuffer: move construction and move assignment. The pending commands travel with the
// values, which live in arena blocks that never move.
void testCommandBufferMove()
{
    using Swelter::Entity;

    [[maybe_unused]] const int alive_before = Tracked::alive;

    // Move construction: nothing is copied, rebuilt or destroyed, and the values keep their addresses
    {
        Swelter::World w;
        const Entity existing = w.create(Position{ 1.f, 2.f });
        {
            Swelter::CommandBuffer a(w);
            // A short string points to itself: it would break if the bytes of the arena were copied
            [[maybe_unused]] const Entity created = a.create(Position{ 3.f, 4.f }, Tracked{ 1 }, Name{ std::string{ "hi" } });
            a.add(existing, Tracked{ 2 });
            debugAssertion(Tracked::alive == alive_before + 2);

            Swelter::CommandBuffer b(std::move(a));
            debugAssertion(Tracked::alive == alive_before + 2);

            b.apply();
            debugAssertion(w.isLive(created) && w.get<Name>(created).s == "hi" && w.get<Position>(created).x == 3.f);
            debugAssertion(w.get<Tracked>(created).value == 1 && w.get<Tracked>(existing).value == 2);
            debugAssertion(Tracked::alive == alive_before + 2);

            // The moved-from buffer is empty, still bound to the same world, and can be reused
            a.apply();
            debugAssertion(Tracked::alive == alive_before + 2);
            [[maybe_unused]] const Entity again = a.create(Position{ 5.f, 5.f });
            a.apply();
            debugAssertion(w.isLive(again) && w.get<Position>(again).x == 5.f);
        }
    }
    debugAssertion(Tracked::alive == alive_before);

    // Move assignment over an empty buffer
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        Swelter::CommandBuffer a(w);
        Swelter::CommandBuffer b(w);

        a.add(e, Health{ 7.f });
        b = std::move(a);
        b.apply();
        debugAssertion(w.has<Health>(e) && w.get<Health>(e).h == 7.f);

        // The moved-from buffer is still usable
        a.add(e, Health{ 8.f });
        a.apply();
        debugAssertion(w.get<Health>(e).h == 8.f);
    }

    // Move assignment over a buffer with pending commands: they are discarded (this prints a warning)
    {
        Swelter::World w;
        const Entity e = w.create(Position{});
        {
            Swelter::CommandBuffer a(w);
            Swelter::CommandBuffer b(w);

            [[maybe_unused]] const Entity lost = b.create(Position{}, Tracked{ 1 });
            a.add(e, Tracked{ 2 });
            debugAssertion(Tracked::alive == alive_before + 2);

            b = std::move(a);
            debugAssertion(!w.valid(lost));                     // its reserved id was released
            debugAssertion(Tracked::alive == alive_before + 1); // its value was destroyed, the one from a survives

            b.apply();
            debugAssertion(w.get<Tracked>(e).value == 2);
            debugAssertion(Tracked::alive == alive_before + 1);
        }
    }
    debugAssertion(Tracked::alive == alive_before);

    // Self move assignment does nothing
    {
        Swelter::World w;
        Swelter::CommandBuffer a(w);
        Swelter::CommandBuffer& alias = a;      // through a reference, to avoid the self-move warning

        [[maybe_unused]] const Entity e = a.create(Position{ 6.f, 6.f }, Tracked{ 1 });
        a = std::move(alias);
        debugAssertion(Tracked::alive == alive_before + 1);     // still pending, nothing was discarded

        a.apply();
        debugAssertion(w.isLive(e) && w.get<Tracked>(e).value == 1);
    }
    debugAssertion(Tracked::alive == alive_before);

    // Buffers in a vector: growing it moves the buffers that were already there, with their pending commands
    {
        Swelter::World w;
        std::vector<Swelter::CommandBuffer> buffers;

        buffers.emplace_back(w);
        [[maybe_unused]] const Entity e = buffers[0].create(Position{ 1.f, 1.f }, Name{ std::string{ "hi" } }, Tracked{ 1 });
        for (int i{}; i < 8; ++i)
        {
            buffers.emplace_back(w);        // reallocates several times
        }

        buffers[0].apply();
        debugAssertion(w.isLive(e) && w.get<Name>(e).s == "hi" && w.get<Position>(e).x == 1.f);
        debugAssertion(Tracked::alive == alive_before + 1);
    }
    debugAssertion(Tracked::alive == alive_before);
}

// System node: a system of any type, used through a pointer to the base as the Schedule will do
void testSystemNode()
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
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health, Position, MP::With<TPlayer>, MP::Without<Name>>>(w, "movement", std::move(sys));

        debugAssertion(node->name == "movement");
        debugAssertion(node->read.count() == 1 && node->read.test(Swelter::CmpRegistry::id<Health>()));
        debugAssertion(node->write.count() == 1 && node->write.test(Swelter::CmpRegistry::id<Position>()));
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
        debugAssertion(visited == 10);
        node->run(w);
        debugAssertion(visited == 20);

        std::size_t moved{ 0 };
        w.query<const Position>().each([&](const Position& p) {
            if (p.y == 2.f) ++moved;
        });
        debugAssertion(moved == 10);
    }

    // Structural changes wait in the buffer until apply()
    {
        World w;
        [[maybe_unused]] const Entity target = w.create(Position{}, Health{ 0.f });
        [[maybe_unused]] const Entity other = w.create(Position{}, Health{ 5.f });

        auto sys = [](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](Entity e, const Health& h) {
                if (h.h <= 0.f) cmd.destroy(e);
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, const Health>>(w, "death", std::move(sys));

        node->run(w);
        debugAssertion(w.valid(target) && w.valid(other));      // still there: nothing applied yet

        node->apply();
        debugAssertion(!w.valid(target) && w.valid(other));

        node->apply();                                           // empty buffer: does nothing
        debugAssertion(w.valid(other));
    }

    // The const World& reads other entities
    {
        World w;
        const Entity leader = w.create(Position{ 7.f, 8.f });
        [[maybe_unused]] const Entity follower = w.create(Health{ 0.f });

        auto sys = [leader](auto& q, CommandBuffer&, const World& world) {
            q.each([&](Health& h) {
                h.h = world.get<Position>(leader).x;
            });
        };
        using L = decltype(sys);
        std::unique_ptr<SystemBase> node = std::make_unique<SystemNode<L, Health>>(w, "follow", std::move(sys));

        node->run(w);
        debugAssertion(w.get<Health>(follower).h == 7.f);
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
        debugAssertion(visited == 1);

        w.create(Health{ 1.f }, Position{});        // new archetype
        w.create(Health{ 1.f }, TPlayer{});         // another one
        visited = 0;
        node->run(w);
        debugAssertion(visited == 3);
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
        debugAssertion(last == 3);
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
        debugAssertion(out == 2);
        debugAssertion(counter.runs == 0);           // the original is untouched: the node runs a copy
    }

    // Destroying the node through the base runs the derived destructor: pending commands are discarded
    {
        [[maybe_unused]] const int alive_before = Tracked::alive;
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
        debugAssertion(w.valid(spawned) && !w.isLive(spawned));
        debugAssertion(Tracked::alive == alive_before + 1);

        node.reset();                                 // never applied (this prints a warning)
        debugAssertion(!w.valid(spawned));
        debugAssertion(Tracked::alive == alive_before);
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
void testScheduleAdd()
{
#ifdef HS_DEBUG_MODE
    using Swelter::World;
    using Swelter::CommandBuffer;

    // A new schedule has no systems
    {
        World w;
        Swelter::Schedule s(w);
        debugAssertion(s.debugSystemCount() == 0);
    }

    // rvalue lambda, lvalue lambda, struct and mutable lambda: in registration order
    {
        World w;
        Swelter::Schedule s(w);

        s.add<const Health, Position>("move", [](auto&, CommandBuffer&, const World&) {});

        auto follow = [](auto&, CommandBuffer&, const World&) {};
        s.add<Health, MP::With<TPlayer>>("follow", follow);                  // lvalue: the schedule keeps a copy

        int out{ 0 };
        s.add<const Health>("count", CountHealth{ &out });

        s.add<const Position, MP::Without<Name>>("mutable", [n = 0](auto&, CommandBuffer&, const World&) mutable { ++n; });

        debugAssertion(s.debugSystemCount() == 4);
        debugAssertion(s.debugSystem(0).name == "move");
        debugAssertion(s.debugSystem(1).name == "follow");
        debugAssertion(s.debugSystem(2).name == "count");
        debugAssertion(s.debugSystem(3).name == "mutable");

        const Swelter::CmpId_t health = Swelter::CmpRegistry::id<Health>();
        const Swelter::CmpId_t position = Swelter::CmpRegistry::id<Position>();

        // move: reads Health, writes Position
        debugAssertion(s.debugSystem(0).read.count() == 1 && s.debugSystem(0).read.test(health));
        debugAssertion(s.debugSystem(0).write.count() == 1 && s.debugSystem(0).write.test(position));

        // follow: writes Health; the With filter is not an access
        debugAssertion(s.debugSystem(1).read.none());
        debugAssertion(s.debugSystem(1).write.count() == 1 && s.debugSystem(1).write.test(health));

        // count: reads Health
        debugAssertion(s.debugSystem(2).read.count() == 1 && s.debugSystem(2).read.test(health));
        debugAssertion(s.debugSystem(2).write.none());

        // mutable: reads Position; the Without filter is not an access
        debugAssertion(s.debugSystem(3).read.count() == 1 && s.debugSystem(3).read.test(position));
        debugAssertion(s.debugSystem(3).write.none());
    }

    // Two schedules over the same world are independent
    {
        World w;
        Swelter::Schedule a(w);
        Swelter::Schedule b(w);

        a.add<const Health>("a1", [](auto&, CommandBuffer&, const World&) {});
        a.add<const Health>("a2", [](auto&, CommandBuffer&, const World&) {});
        b.add<const Health>("a1", [](auto&, CommandBuffer&, const World&) {});   // same name, other schedule: allowed

        debugAssertion(a.debugSystemCount() == 2 && b.debugSystemCount() == 1);
    }

    // Moving a schedule takes its systems
    {
        World w;
        Swelter::Schedule a(w);
        a.add<const Health>("only", [](auto&, CommandBuffer&, const World&) {});

        Swelter::Schedule b(std::move(a));
        debugAssertion(b.debugSystemCount() == 1 && b.debugSystem(0).name == "only");
    }
#endif
}

// Schedule::add: systems that must not compile. Uncomment one at a time to see the message.
void testScheduleSignature()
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
void testScheduleRun()
{
    using Swelter::Entity;
    using Swelter::World;
    using Swelter::CommandBuffer;

    // An empty schedule does nothing
    {
        World w;
        [[maybe_unused]] const Entity e = w.create(Position{ 1.f, 1.f });
        Swelter::Schedule s(w);
        s.run();
        debugAssertion(w.isLive(e) && w.get<Position>(e).x == 1.f);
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
        debugAssertion((trace == std::vector<std::string>{ "a", "b", "c", "a", "b", "c" }));
    }

    // Values are written at once: the next system sees them in the same frame
    {
        World w;
        [[maybe_unused]] const Entity e = w.create(Position{ 0.f, 0.f }, Health{ 2.f });
        Swelter::Schedule s(w);
        float seen{ 0.f };

        s.add<const Health, Position>("move", [](auto& q, CommandBuffer&, const World&) {
            q.each([](const Health& h, Position& p) { p.x += h.h; });
        });
        s.add<const Position>("read", [&seen](auto& q, CommandBuffer&, const World&) {
            q.each([&](const Position& p) { seen = p.x; });
        });

        s.run();
        debugAssertion(seen == 2.f && w.get<Position>(e).x == 2.f);
        s.run();
        debugAssertion(seen == 4.f);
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
        debugAssertion(death_visits == 5);                    // its own destroy is not applied yet
        debugAssertion(render_visits == 4);                   // registered later: the dead one is gone

        death_visits = render_visits = 0;
        s.run();
        debugAssertion(death_visits == 4 && render_visits == 4);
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
        debugAssertion(positions == 1);
        s.run();
        debugAssertion(positions == 2);                       // one more every frame
    }

    // The const World& reads entities outside the query
    {
        World w;
        const Entity leader = w.create(Position{ 5.f, 0.f });
        [[maybe_unused]] const Entity follower = w.create(Health{ 0.f });
        Swelter::Schedule s(w);

        s.add<Position, MP::Without<Health>>("leader", [](auto& q, CommandBuffer&, const World&) {
            q.each([](Position& p) { p.x += 1.f; });
        });
        s.add<Health>("follow", [leader](auto& q, CommandBuffer&, const World& world) {
            q.each([&](Health& h) { h.h = world.get<Position>(leader).x; });
        });

        s.run();
        debugAssertion(w.get<Health>(follower).h == 6.f);         // the leader moved first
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
        debugAssertion(frames == 3);
        debugAssertion(counted == 6);                         // 2 entities x 3 frames
    }

    // The buffer is reused every frame: create and destroy the same entity, nothing leaks
    {
        [[maybe_unused]] const int alive_before = Tracked::alive;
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
                debugAssertion(Tracked::alive == alive_before);     // created and destroyed in the same frame
            }
        }
        debugAssertion(Tracked::alive == alive_before);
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
        s.add<const Health, MP::Without<TPlayer>>("health", [](auto& q, CommandBuffer& cmd, const World&) {
            q.each([&](Entity e, const Health& h) {
                if (h.h <= 0.f) cmd.destroy(e);
            });
        });
        s.add<const Position>("render", [&rendered](auto& q, CommandBuffer&, const World&) {
            rendered = 0;
            q.each([&](const Position&) { ++rendered; });
        });

        s.run();
        debugAssertion(rendered == count - count / 3);       // the ones with Health 0 died before render

        std::size_t players{ 0 };
        w.query<const Position, MP::With<TPlayer>>().each([&]([[maybe_unused]] const Position& p) {
            ++players;
            debugAssertion(p.y == 1.f);
        });
        debugAssertion(players == count / 3);
    }
}

int main() {

    logInit();

    testChunkPool();
    testArchetype();
    testEntityTable();
    testTableArchetypeIntegration();
    testWorldGraph();
    testWorldCreate();
    testWorldDestroy();
    testWorldAddRemove();
    testBundleGraph();
    testBundleRegistryCvref();
    testWorldBundles();
    testWorldAddNonAssignable();

    testFilter();
    testBaseT();
    testQueryAccessModes();
    testQueryMatch();
    testQueryColumns();
    testQueryIncremental();
    testQueryEachChunk();
    testQueryEach();
    testQueryTerms();
    testQueryEdgeCases();
    testCommandArena();
    testCommandBufferOperations();
    testCommandBufferAdd();
    testCommandBufferOrder();
    testCommandBufferLifetime();
    testCommandBufferMove();
    testSystemNode();
    testScheduleAdd();
    testScheduleSignature();
    testScheduleRun();

    return 0;
}
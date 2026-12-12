/**
 * @file test_storage.cpp
 * @brief Tests of the storage: chunk pool, archetypes and entity table.
 */

#include "common.hpp"

// Chunk pool. Runs first (Storage is the first suite in tests/main.cpp): the counters assume a pool that has never been used
TEST(Storage, ChunkPool)
{
    // LIFO reuse: a returned chunk is the next one handed out
    Swelter::Chunk* first = Swelter::ChunkPool::allocate();
    Swelter::ChunkPool::deallocate(first);
    Swelter::Chunk* reused = Swelter::ChunkPool::allocate();
    CHECK(first == reused);
    CHECK(Swelter::ChunkPool::ownedCount() == 1);
    CHECK(Swelter::ChunkPool::freeCount() == 0);
    Swelter::ChunkPool::deallocate(reused);

    // Alignment and no overlap between any pair of chunks
    std::array<Swelter::Chunk*, 5> chunks;
    for (auto& chunk : chunks)
    {
        chunk = Swelter::ChunkPool::allocate();
    }

    for (std::size_t i{}; i < chunks.size(); ++i)
    {
        const auto a = reinterpret_cast<std::uintptr_t>(chunks[i]);
        CHECK(a % Swelter::COLUMN_ALIGN == 0);

        for (std::size_t j = i + 1; j < chunks.size(); ++j)
        {
            const auto b = reinterpret_cast<std::uintptr_t>(chunks[j]);
            CHECK(std::max(a, b) - std::min(a, b) >= Swelter::CHUNK_SIZE);
        }
    }

    // Counters: the first chunk was reused, so only 5 were ever allocated
    CHECK(Swelter::ChunkPool::ownedCount() == chunks.size());
    CHECK(Swelter::ChunkPool::freeCount() == 0);

    for (std::size_t i{}; i < 4; ++i)
    {
        Swelter::ChunkPool::deallocate(chunks[i]);
    }
    CHECK(Swelter::ChunkPool::ownedCount() == 5);
    CHECK(Swelter::ChunkPool::freeCount() == 4);

    // Allocating again must reuse a free chunk, not allocate a new one
    chunks[0] = Swelter::ChunkPool::allocate();
    CHECK(Swelter::ChunkPool::ownedCount() == 5);
    CHECK(Swelter::ChunkPool::freeCount() == 3);
}

// Layout, archetype rows and columns, removeRow and the archetype destructor.
// Runs right after ChunkPool: it relies on the chunks that test left in the pool
TEST(Storage, Archetype)
{
    Swelter::CmpRegistry::registerComponents<Position, Health>();
    std::vector<Swelter::ComponentInfo> g;
    g.push_back(Swelter::CmpRegistry::info<Position>());
    g.push_back(Swelter::CmpRegistry::info<Health>());
    Swelter::ArchetypeLayout layout = Swelter::computeLayout(g);
    CHECK(layout.capacity == 816);
    CHECK(layout.offsets[0] == 6528);
    CHECK(layout.offsets[1] == 13056);

    // Archetype: chunks are only requested when the first row arrives
    std::vector<Swelter::CmpId_t> ids = { Swelter::CmpRegistry::id<Position>(),Swelter::CmpRegistry::id<Health>() };
    std::ranges::sort(ids);
    Swelter::Archetype arch{ ids };
    const std::uint32_t capacity = arch.layout.capacity;
    CHECK(arch.getChunks().empty());
    CHECK(arch.bitset.test(Swelter::CmpRegistry::id<Position>()));
    CHECK(arch.bitset.test(Swelter::CmpRegistry::id<Health>()));
    CHECK(arch.bitset.count() == 2);

    // Fill exactly one chunk: every row lands in chunk 0, in order
    for (std::size_t i{}; i < capacity; ++i)
    {
        Swelter::RowLocation info = arch.addRow(Swelter::Entity{ static_cast<std::uint32_t>(i),static_cast<std::uint32_t>(i) });
        CHECK(info.chunk_idx == 0 && info.row == i);
    }
    CHECK(arch.getChunks().size() == 1);
    CHECK(arch.getChunks()[0].count == capacity);

    // One more row opens a second chunk at row 0
    Swelter::RowLocation extra = arch.addRow(Swelter::Entity{ capacity });
    CHECK(extra.chunk_idx == 1 && extra.row == 0);
    CHECK(arch.getChunks().size() == 2);
    CHECK(arch.getChunks()[1].count == 1);

    // The archetype took its 2 chunks from the free list of the pool (5 owned, 3 free before)
    CHECK(Swelter::ChunkPool::ownedCount() == 5);
    CHECK(Swelter::ChunkPool::freeCount() == 1);

    // Entity column: each row holds the entity it was added with
    for (std::size_t c{}; c < arch.getChunks().size(); ++c)
    {
        const auto& desc = arch.getChunks()[c];
        const std::span<Swelter::Entity> entities = arch.getEntities(c);
        for (std::size_t r{}; r < desc.count; ++r)
        {
            CHECK(entities[r].index == c * capacity + r);
        }
    }

    // Component columns: start where the layout says and are aligned
    Position* pos_col = arch.getColumn<Position>(0);
    Health* hp_col = arch.getColumn<Health>(0);
    CHECK(reinterpret_cast<std::byte*>(pos_col) == arch.getChunks()[0].chunk->data + arch.layout.offsets[0]);
    CHECK(reinterpret_cast<std::byte*>(hp_col) == arch.getChunks()[0].chunk->data + arch.layout.offsets[1]);
    CHECK(reinterpret_cast<std::uintptr_t>(pos_col) % Swelter::COLUMN_ALIGN == 0);
    CHECK(reinterpret_cast<std::uintptr_t>(hp_col) % Swelter::COLUMN_ALIGN == 0);

    // Write every row of chunk 0, then read everything back
    for (std::size_t i{}; i < capacity; ++i)
    {
        std::construct_at(pos_col + i, Position{ static_cast<float>(i), static_cast<float>(i) + 0.5f });
        std::construct_at(hp_col + i, Health{ static_cast<float>(i) * 2 });
    }
    for (std::size_t i{}; i < capacity; ++i)
    {
        CHECK(pos_col[i].x == static_cast<float>(i));
        CHECK(pos_col[i].y == static_cast<float>(i) + 0.5f);
        CHECK(hp_col[i].h == static_cast<float>(i) * 2);
    }

    // Columns of different chunks are independent
    std::construct_at(arch.getColumn<Health>(1), Health{ -1.f });
    CHECK(arch.getColumn<Health>(1)->h == -1.f);
    CHECK(hp_col[0].h == 0.f);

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
    CHECK(rm_arch.getChunks().size() == 2);
    CHECK(rm_arch.getChunks()[1].count == 2);
    const std::size_t free_before = Swelter::ChunkPool::freeCount();

    // 1. Remove a middle row: the last row of the last chunk (entity rm_rows - 1) fills the hole
    std::optional<Swelter::Entity> moved = rm_arch.removeRow(0, 5);
    const std::uint32_t last_e = static_cast<std::uint32_t>(rm_rows - 1);
    CHECK(moved.has_value() && moved->index == last_e);
    CHECK(rm_arch.getEntities(0)[5].index == last_e);
    CHECK(rm_arch.getColumn<Position>(0)[5].x == static_cast<float>(last_e));
    CHECK(rm_arch.getColumn<Health>(0)[5].h == static_cast<float>(last_e) * 2);
    CHECK(rm_arch.getColumn<Name>(0)[5].s == longName(last_e));
    CHECK(rm_arch.getChunks()[1].count == 1);
    // Neighbour rows are untouched
    CHECK(rm_arch.getEntities(0)[4].index == 4 && rm_arch.getEntities(0)[6].index == 6);
    CHECK(rm_arch.getColumn<Name>(0)[6].s == longName(6));

    // 2. Remove the only row of chunk 1: it is the last row, nothing moves and the chunk goes back to the pool
    CHECK(!rm_arch.removeRow(1, 0).has_value());
    CHECK(rm_arch.getChunks().size() == 1);
    CHECK(rm_arch.getChunks()[0].count == rm_cap);
    CHECK(Swelter::ChunkPool::freeCount() == free_before + 1);

    // 3. Remove the last row of chunk 0: nothing moves
    CHECK(!rm_arch.removeRow(0, rm_cap - 1).has_value());
    CHECK(rm_arch.getChunks()[0].count == rm_cap - 1);

    // 4. Remove a middle row when the last row is in the same chunk
    const std::uint64_t same_chunk_last = rm_arch.getEntities(0)[rm_cap - 2].index;
    moved = rm_arch.removeRow(0, 10);
    CHECK(moved.has_value() && moved->index == same_chunk_last);
    CHECK(rm_arch.getEntities(0)[10].index == same_chunk_last);
    CHECK(rm_arch.getColumn<Name>(0)[10].s == longName(same_chunk_last));
    CHECK(rm_arch.getChunks()[0].count == rm_cap - 2);

    // Destructor: every non trivial component is destroyed exactly once and every chunk goes back to the pool
    std::size_t free_before_dtor = 0;
    std::size_t dtor_chunks = 0;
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
        CHECK(tr_arch.getChunks().size() == 3);
        CHECK(Tracked::alive == static_cast<int>(tr_rows));

        // removeRow neither loses nor duplicates objects: one less alive per removed row
        tr_arch.removeRow(0, 7);                                    // middle row, the last row moves into it
        CHECK(Tracked::alive == static_cast<int>(tr_rows) - 1);
        CHECK(tr_arch.getColumn<Tracked>(0)[7].value == static_cast<int>(tr_rows) - 1);
        tr_arch.removeRow(2, tr_arch.getChunks()[2].count - 1);    // last row, nothing moves
        CHECK(Tracked::alive == static_cast<int>(tr_rows) - 2);

        free_before_dtor = Swelter::ChunkPool::freeCount();
        dtor_chunks = tr_arch.getChunks().size();
    }
    CHECK(Tracked::alive == 0);
    CHECK(Swelter::ChunkPool::freeCount() == free_before_dtor + dtor_chunks);
}

// Entity table: reserve, release, pages, free list, isAlive and place
TEST(Storage, EntityTable)
{
    Swelter::EntityTable table;

    Swelter::Entity e0 = table.reserve();
    Swelter::Entity e1 = table.reserve();
    Swelter::Entity e2 = table.reserve();
    CHECK(e0.index == 0 && e0.generation == 0);
    CHECK(e1.index == 1 && e1.generation == 0);
    CHECK(e2.index == 2 && e2.generation == 0);
    table.release(e2);
    Swelter::Entity e3 = table.reserve();
    CHECK(e3.index == 2 && e3.generation == 1);
    table.release(e3);
    Swelter::Entity e4 = table.reserve();
    CHECK(e4.index == 2 && e4.generation == 2);

    // Null entity: a default constructed Entity is the null one
    CHECK(Swelter::Entity{} == Swelter::NULL_ENTITY);
    CHECK(e0 != Swelter::NULL_ENTITY);

    // LIFO with two free indices: the last released comes back first, then a new index
    table.release(e0);
    table.release(e1);
    Swelter::Entity r1 = table.reserve();
    Swelter::Entity r0 = table.reserve();
    Swelter::Entity fresh = table.reserve();
    CHECK(r1.index == 1 && r1.generation == 1);
    CHECK(r0.index == 0 && r0.generation == 1);
    CHECK(fresh.index == 3 && fresh.generation == 0);

    // Pages: indices keep growing across the page boundary
    Swelter::EntityTable paged;
    const std::size_t paged_count = Swelter::ENTITY_PAGE_SIZE + 1;
    std::vector<Swelter::Entity> paged_es;
    for (std::size_t i{}; i < paged_count; ++i)
    {
        paged_es.push_back(paged.reserve());
        CHECK(paged_es.back().index == i && paged_es.back().generation == 0);
    }

    // Free list across pages: release one index from page 1, then one from page 0
    paged.release(paged_es[Swelter::ENTITY_PAGE_SIZE]);
    paged.release(paged_es[5]);
    Swelter::Entity from_p0 = paged.reserve();
    Swelter::Entity from_p1 = paged.reserve();
    CHECK(from_p0.index == 5 && from_p0.generation == 1);
    CHECK(from_p1.index == Swelter::ENTITY_PAGE_SIZE && from_p1.generation == 1);
    paged_es[5] = from_p0;
    paged_es[Swelter::ENTITY_PAGE_SIZE] = from_p1;

    // Long free list: release everything in order, it comes back in reverse order
    for (const Swelter::Entity& e : paged_es)
    {
        paged.release(e);
    }
    for (std::size_t i{}; i < paged_count; ++i)
    {
        Swelter::Entity e = paged.reserve();
        const Swelter::Entity& old = paged_es[paged_count - 1 - i];
        CHECK(e.index == old.index && e.generation == old.generation + 1);
    }
    // Free list empty again: the next index is a new one
    Swelter::Entity next_new = paged.reserve();
    CHECK(next_new.index == paged_count);

    // isAlive: the generation tells a live handle from an old copy with the same index
    CHECK(table.isAlive(e4));
    CHECK(!table.isAlive(e3));                         // same index as e4, older generation
    CHECK(!table.isAlive(e0) && !table.isAlive(e1));   // released, their indices are reused by r0 and r1
    CHECK(table.isAlive(r0) && table.isAlive(r1));
    CHECK(!table.isAlive(Swelter::NULL_ENTITY));
    CHECK(!table.isAlive(Swelter::Entity{ 100, 0 }));    // index never handed out

    // place, location and isPlaced: a reserved entity has no row until it is placed
    CHECK(!table.isPlaced(fresh));
    table.place(fresh, 7, Swelter::RowLocation{ 2, 3 });
    CHECK(table.isPlaced(fresh));
    const Swelter::EntityLocation fresh_loc = table.location(fresh);
    CHECK(fresh_loc.archetype == 7);
    CHECK(fresh_loc.location.chunk_idx == 2 && fresh_loc.location.row == 3);

    // A reused index starts unplaced again
    table.release(fresh);
    Swelter::Entity fresh_again = table.reserve();
    CHECK(fresh_again.index == fresh.index && fresh_again.generation == fresh.generation + 1);
    CHECK(!table.isPlaced(fresh_again));

    // Retirement: an index whose generation reaches the max never goes back to the free list
    Swelter::EntityTable retire;
    const Swelter::Entity victim = retire.reserve();
    retire.debugSetGeneration(victim.index, UINT32_MAX - 1);
    const Swelter::Entity last_gen{ victim.index, UINT32_MAX - 1 };
    CHECK(!retire.isAlive(victim));
    CHECK(retire.isAlive(last_gen));
    retire.release(last_gen);
    CHECK(!retire.isAlive(last_gen));

    const Swelter::Entity not_retired = retire.reserve();
    CHECK(not_retired.index == victim.index + 1 && not_retired.generation == 0);  // new index, not the retired one
    // Control: a normal index does go back to the free list
    retire.release(not_retired);
    const Swelter::Entity reused_again = retire.reserve();
    CHECK(reused_again.index == not_retired.index && reused_again.generation == 1);
}

// Entity table + archetype by hand, without the world
TEST(Storage, TableArchetypeIntegration)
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
        std::size_t destroyed = 0;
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
        std::size_t live = 0;
        for (const Swelter::Entity& e : it_es)
        {
            if (!it_table.isAlive(e)) continue;
            ++live;

            const Swelter::EntityLocation loc = it_table.location(e);
            CHECK(loc.archetype == it_arch_id);
            CHECK(it_arch.getEntities(loc.location.chunk_idx)[loc.location.row] == e);
            CHECK(it_arch.getColumn<Position>(loc.location.chunk_idx)[loc.location.row].x == static_cast<float>(e.index));
            CHECK(it_arch.getColumn<Name>(loc.location.chunk_idx)[loc.location.row].s == longName(e.index));
        }

        // Rows in the archetype == live entities in the table
        std::size_t rows = 0;
        for (const auto& desc : it_arch.getChunks())
        {
            rows += desc.count;
        }
        CHECK(live == it_rows - destroyed);
        CHECK(rows == live);
    }
}


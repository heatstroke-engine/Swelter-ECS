#pragma once

/**
 * @file chunk.hpp
 * @brief Fixed-size memory chunks and the global pool that recycles them.
 */

#include <swelter/config.hpp>
#include <swelter/assert.hpp>
#include <memory>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cstddef>


namespace Swelter
{
    /**
     * @brief Raw block of CHUNK_SIZE bytes aligned to COLUMN_ALIGN.
     *
     * It holds the rows of an archetype in SoA layout. It has no header: the row
     * count and other metadata live in the archetype (Archetype::ChunkDescriptor).
     * It can't be copied or moved, so pointers to its data stay valid.
     * @note The data is left uninitialized on purpose: the archetype constructs the objects in place.
     */
    struct alignas(COLUMN_ALIGN) Chunk
    {
        static_assert(CHUNK_SIZE % COLUMN_ALIGN == 0);

        Chunk() = default;

        // Deleted functions
        Chunk(const Chunk&) = delete;
        Chunk(Chunk&&) = delete;
        Chunk& operator=(const Chunk&) = delete;
        Chunk& operator=(Chunk&&) = delete;
        // Chunk data
        std::byte data[CHUNK_SIZE]; ///< Raw storage of the chunk.
    };
    static_assert(sizeof(Chunk) == CHUNK_SIZE);


    /**
     * @brief Pool of chunks of one World, shared by all its archetypes.
     *
     * Each World owns one pool and passes it to its archetypes. Chunks are not returned to
     * the system while the World lives: a freed chunk goes back to the pool and any archetype
     * of the same World can reuse it. Since all chunks have the same size, there is no
     * external fragmentation. The pool owns every chunk it creates and frees them when it is
     * destroyed, together with its World.
     *
     * In debug (SWELTER_DEBUG) allocated chunks are filled with 0xCD and freed
     * chunks with 0xDD, to spot reads of uninitialized or freed memory.
     * @note Not synchronized, and it doesn't need to be (D-10): chunks are only taken and
     *       returned by structural changes, which happen in the barriers of its World, on one
     *       thread. Two Worlds on two threads don't share anything, because each has its own pool.
     * @warning The archetypes keep a reference to the pool: it must outlive them (World
     *          declares it before its archetypes, so it is destroyed after them).
     */
    struct ChunkPool
    {

        ChunkPool() = default;

        /**
         * @brief Gets a chunk: the last freed one (LIFO), or a new one if the pool has none.
         *
         * LIFO reuse returns the chunk most likely to still be in cache.
         * @return A non-null chunk with uninitialized data.
         */
         Chunk* allocate()
        {
            Chunk* ret = nullptr;

            if(frees.empty())
            {
                // Reserve first, so deallocate can always push into frees without allocating.
                frees.reserve(owned.size() + 1);
                owned.emplace_back(std::make_unique_for_overwrite<Chunk>());
                ret = owned.back().get();
            }
            else
            {
                ret = frees.back();
                frees.pop_back();
            }
            #if SWELTER_DEBUG
                std::memset(ret->data,0xCD, CHUNK_SIZE);
            #endif

            return ret;
        }

        /**
         * @brief Returns a chunk to the pool so it can be reused.
         *
         * The objects in the chunk must have been destroyed before: the pool doesn't call any destructor.
         * @param chunk Chunk to return.
         * @pre @p chunk is not null, was obtained with allocate() and is not already free.
         */
         void deallocate(Chunk* chunk) noexcept
        {
            SWELTER_ASSERT(chunk != nullptr);
            SWELTER_ASSERT(std::ranges::find(frees, chunk) == frees.end());
            SWELTER_ASSERT(std::ranges::find(owned, chunk, &std::unique_ptr<Swelter::Chunk>::get) != owned.end());

            #if SWELTER_DEBUG
                std::memset(chunk->data,0xDD, CHUNK_SIZE);
            #endif

            frees.emplace_back(chunk);
        }

        /**
         * @brief Number of chunks created by the pool (free and in use).
         */
         std::size_t ownedCount() const noexcept
        {
            return owned.size();
        }

        /**
         * @brief Number of chunks currently free in the pool.
         */
         std::size_t freeCount() const noexcept
        {
            return frees.size();
        }

        ChunkPool(const ChunkPool&) = delete;
        ChunkPool& operator=(const ChunkPool&) = delete;
        ChunkPool(ChunkPool&&) = delete;
        ChunkPool& operator=(ChunkPool&&) = delete;

        private:
            std::vector<Chunk*> frees;
            std::vector<std::unique_ptr<Chunk>> owned;
    };
}

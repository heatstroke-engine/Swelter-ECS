#pragma once

/**
 * @file commandbuffer.hpp
 * @brief Command buffers: structural changes recorded while iterating and applied later.
 */

#include <swelter/config.hpp>
#include <swelter/archetype.hpp>
#include <warning.hpp>
#include <memory>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cstddef>
#include <bit>

namespace Swelter
{

    namespace detail
    {
        constexpr std::size_t BLOCK_ALIGN = COLUMN_ALIGN;   ///< Alignment of a block: the largest alignment a component can have.
        constexpr std::size_t BLOCK_SIZE = CHUNK_SIZE;      ///< Size of a block, in bytes.
        compileTimeAssertion(BLOCK_SIZE >= (CHUNK_SIZE / MIN_CHUNK_CAPACITY), "A block must fit any component: a component fits at least MIN_CHUNK_CAPACITY times in a chunk.");

        /**
         * @brief Fixed-size piece of memory of a CommandArena.
         *
         * Aligned to BLOCK_ALIGN, so aligning an offset inside it also aligns the address.
         */
        struct alignas(BLOCK_ALIGN) Block
        {
            std::byte data[BLOCK_SIZE];     ///< Raw memory where the values are built.
        };

        /**
         * @brief Linear allocator for the values recorded in a command buffer.
         *
         * Hands out aligned pieces of memory from fixed-size blocks. A block never moves once
         * it is allocated, so a value built in it keeps its address until it is destroyed: values
         * like a `std::string` with small string optimization (which points to itself) stay valid.
         * A `std::vector<std::byte>` would copy the bytes when it grows, which breaks them.
         *
         * Allocating is moving a cursor: when the value doesn't fit in the current block,
         * it goes to the next one, allocating it only if it doesn't exist yet. clear() resets
         * the cursor and keeps the blocks, so once the arena has grown to its largest size it
         * doesn't allocate memory again.
         *
         * The arena only manages bytes: it doesn't build or destroy objects. That is up to the caller.
         *
         * @note The first block is allocated on the first allocate(), so an arena that is never
         *       used (e.g. the buffer of a system that records no commands) takes no memory.
         * @note It can be moved but not copied: the blocks keep their addresses after a move.
         *       A moved-from arena is left without blocks, like a new one, and can be used again.
         * @warning Not thread-safe: each thread must use its own arena.
         */
        struct CommandArena
        {
            /**
             * @brief Creates an empty arena. It doesn't allocate memory.
             */
            CommandArena() = default;

            CommandArena(CommandArena&& other) noexcept
                : blocks(std::move(other.blocks)),
                  current(other.current),
                  offset(other.offset)
            {
                other.current = 0;
                other.offset = 0;
            }

            CommandArena& operator=(CommandArena&& other) noexcept
            {
                if(this != &other)
                {
                    blocks = std::move(other.blocks);
                    current = other.current;
                    offset = other.offset;
                    other.current = 0;
                    other.offset = 0;
                }

                return *this;
            }

            CommandArena(const CommandArena&) = delete;
            CommandArena& operator=(const CommandArena&) = delete;

            /**
             * @brief Hands out @p size bytes aligned to @p align.
             *
             * The memory is not initialized, it doesn't move while the arena is alive and it
             * stays reserved until clear(). Allocates a new block only when the value doesn't fit
             * in the current one and there is no next block to reuse.
             * @param size Number of bytes.
             * @param align Alignment of the address.
             * @return Address of the first byte.
             * @pre `align` is a power of two not greater than BLOCK_ALIGN (checked only in debug).
             * @pre `0 < size <= BLOCK_SIZE` (checked only in debug).
             */
            void* allocate(const std::size_t size, const std::size_t align)
            {
                debugAssertion(std::has_single_bit(align) && align <= BLOCK_ALIGN);
                debugAssertion(size > 0 && size <= BLOCK_SIZE);

                if(blocks.empty())
                {
                    blocks.push_back(std::make_unique_for_overwrite<Block>());
                }

                std::size_t start = detail::align_up(offset, align);

                if(start + size > BLOCK_SIZE)
                {
                    ++current;
                    offset = 0;
                    if(current == blocks.size())
                    {
                        blocks.push_back(std::make_unique_for_overwrite<Block>());
                    }
                    start = detail::align_up(offset, align);
                }

                void* ret = blocks[current]->data + start;
                offset = start + size;

                return ret;
            }

            /**
             * @brief Marks all the memory as free again, keeping the blocks.
             *
             * The next allocations reuse the same blocks from the start.
             * @warning It doesn't destroy anything: every object built in the arena must be
             *          destroyed before, or it leaks (and its memory is overwritten).
             */
            void clear()
            {
                current = offset = 0;
            }

            #ifdef HS_DEBUG_MODE
                /**
                 * @brief Test only: number of blocks allocated so far.
                 *
                 * Only available in debug builds.
                 */
                std::size_t debugBlockCount() const noexcept
                {
                    return blocks.size();
                }
            #endif

            private:
                std::vector<std::unique_ptr<Block>> blocks{};   ///< Allocated blocks. The vector may reallocate, the blocks never move.
                std::size_t current{0};                         ///< Index of the block being filled.
                std::size_t offset{0};                          ///< Bytes used in the current block: where the next allocation starts.

        };
    } // namespace detail

    class CommandBuffer
    {
        private:

    };
} // namespace Swelter

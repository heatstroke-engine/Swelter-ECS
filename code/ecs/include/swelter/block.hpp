#pragma once

/**
 * @file block.hpp
 * @brief Low-level memory helpers: align_up and the fixed-size block shared by the linear
 *        allocators (CommandArena and SingletonArena).
 *
 * It only depends on config.hpp, so low-level headers can use it without including the World.
 */

#include <swelter/config.hpp>
#include <warning.hpp>
#include <cstddef>

namespace Swelter
{
    namespace detail
    {
        /**
         * @brief Rounds @p val up to the next multiple of @p align.
         * @param val Value to round.
         * @param align Alignment. Must be a power of two.
         * @return The smallest multiple of @p align that is not less than @p val.
         */
        template <typename T>
        constexpr inline T align_up(T val, T align)
        {
            return (val + (align - 1)) & ~(align - 1);
        }

        constexpr std::size_t BLOCK_ALIGN = COLUMN_ALIGN;   ///< Alignment of a block: the largest alignment a component can have.
        constexpr std::size_t BLOCK_SIZE = CHUNK_SIZE;      ///< Size of a block, in bytes.
        compileTimeAssertion(BLOCK_SIZE >= (CHUNK_SIZE / MIN_CHUNK_CAPACITY), "A block must fit any component: a component fits at least MIN_CHUNK_CAPACITY times in a chunk.");

        /**
         * @brief Fixed-size piece of memory of a CommandArena or a SingletonArena.
         *
         * Aligned to BLOCK_ALIGN, so aligning an offset inside it also aligns the address.
         */
        struct alignas(BLOCK_ALIGN) Block
        {
            std::byte data[BLOCK_SIZE];     ///< Raw memory where the values are built.
        };
    } // namespace detail
} // namespace Swelter

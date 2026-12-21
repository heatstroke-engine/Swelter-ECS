#pragma once

/**
 * @file config.hpp
 * @brief Compile-time configuration constants of the Swelter ECS.
 */

#include <swelter/assert.hpp>
#include <cstddef>
#include <bit>

/**
 * @def SWELTER_RESTRICT
 * @brief Marks a pointer parameter as the only way to reach its memory inside the function (`__restrict`).
 *
 * It is a promise to the compiler: while the function runs, the memory it points to is not read or
 * written through any other pointer. With it, the compiler knows that writing one column cannot change
 * another, so it can vectorize loops it would otherwise keep scalar. MSVC needs it: without it, it does
 * not vectorize a loop that reads one column and writes another (reason 1200 of `/Qvec-report:2`),
 * because it cannot prove they don't overlap.
 *
 * The columns of a chunk never overlap, so the ECS can make this promise inside its own loops.
 * Breaking it is undefined behavior, and the compiler does not check it.
 * Empty on compilers that don't support it: the code stays correct, only without the optimization.
 */
#if defined(_MSC_VER) || defined(__GNUC__) || defined(__clang__)
    #define SWELTER_RESTRICT __restrict
#else
    #define SWELTER_RESTRICT
#endif

/**
 * @def SWELTER_CHUNK_KB
 * @brief Size of a chunk in KB (16 by default), chosen at compile time.
 *
 * Define it before including Swelter, or from the build (`-DSWELTER_CHUNK_KB=32`, or
 * `target_compile_definitions` in CMake), to build the ECS with another chunk size. The benchmarks
 * use it to compare 16, 32 and 64 KB with the same code (`hsecs_benchmarks`, `hsecs_benchmarks_32`
 * and `hsecs_benchmarks_64`).
 *
 * It must be a power of 2 (checked at compile time). Every translation unit of a program must see
 * the same value: Chunk, ChunkPool and Archetype are defined with CHUNK_SIZE, so mixing sizes would
 * break the One Definition Rule.
 * It also sets the size of the blocks of the CommandArena, which uses CHUNK_SIZE.
 * @see CHUNK_SIZE
 */
#ifndef SWELTER_CHUNK_KB
    #define SWELTER_CHUNK_KB 16
#endif

/**
 * @def SWELTER_MAX_BUNDLES
 * @brief Maximum number of bundles that can be registered (4096 by default), chosen at compile time.
 *
 * Define it before including Swelter, or from the build (`-DSWELTER_MAX_BUNDLES=8192`, or
 * `target_compile_definitions` in CMake), if a program uses more different bundles. Every
 * translation unit of a program must see the same value: the BundleRegistry is shared, so mixing
 * sizes would break the One Definition Rule.
 * @see MAX_BUNDLES
 */
#ifndef SWELTER_MAX_BUNDLES
    #define SWELTER_MAX_BUNDLES 4096
#endif

namespace Swelter
{
    constexpr std::size_t bytes_in_kb = 1024;   ///< Number of bytes in a KB.
    constexpr std::size_t number_of_kb = SWELTER_CHUNK_KB;    ///< Size of a chunk, in KB (see SWELTER_CHUNK_KB).
    static_assert(std::has_single_bit(number_of_kb), "SWELTER_CHUNK_KB must be a power of 2");

    /**
     * @brief Size in bytes of every chunk (16 KB by default, see SWELTER_CHUNK_KB).
     *
     * All the chunks have the same size, so the pool never fragments.
     */
    constexpr std::size_t CHUNK_SIZE = number_of_kb * bytes_in_kb;

    /**
     * @brief Minimum number of rows that a chunk must hold.
     *
     * Keeps the padding waste of a chunk at 1/16 or less.
     * @see computeLayout
     */
    constexpr std::size_t MIN_CHUNK_CAPACITY = 16;

    /**
     * @brief Alignment in bytes of every column inside a chunk (one cache line).
     *
     * Columns never share a cache line (no false sharing between threads) and SIMD accesses are aligned.
     * Components with a stricter alignment are rejected by the Component concept.
     */
    constexpr std::size_t COLUMN_ALIGN = 64;

    /**
     * @brief Maximum number of component types that can be registered.
     *
     * It is also the size of the archetype bitset.
     * @see CmpRegistry
     */
    constexpr std::size_t MAX_COMPONENTS = 256;

    /**
     * @brief Maximum number of bundles that can be registered (4096 by default, see SWELTER_MAX_BUNDLES).
     *
     * @see BundleRegistry
     */
    constexpr std::size_t MAX_BUNDLES = SWELTER_MAX_BUNDLES;

    /**
     * @brief Maximum number of singleton types that can be registered.
     *
     * It is also the size of the bitsets that record which singletons a system reads and writes.
     * @see SingletonRegistry
     */
    constexpr std::size_t MAX_SINGLETONS = 64;

    /**
     * @brief Number of records in each page of the EntityTable.
     *
     * Must be a power of two, so finding a record needs no division (see PAGE_SHIFT and PAGE_MASK).
     * With 16 B records, a page takes 16 KB.
     * @see EntityTable
     */
    constexpr std::size_t ENTITY_PAGE_SIZE = 1024;
    static_assert(std::has_single_bit(ENTITY_PAGE_SIZE));

    /**
     * @brief Page of an entity index: `index >> PAGE_SHIFT` (log2 of ENTITY_PAGE_SIZE).
     */
    constexpr std::size_t PAGE_SHIFT = std::countr_zero(ENTITY_PAGE_SIZE);

    /**
     * @brief Position of an entity index inside its page: `index & PAGE_MASK`.
     */
    constexpr std::size_t PAGE_MASK = ENTITY_PAGE_SIZE - 1;

    /**
     * @brief Cache line size used to avoid false sharing on critical data.
     */
    constexpr std::size_t CACHE_LINE_SIZE = 64;

} // namespace Swelter

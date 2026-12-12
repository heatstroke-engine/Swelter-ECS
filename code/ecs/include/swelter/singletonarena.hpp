#pragma once

/**
 * @file singletonarena.hpp
 * @brief SingletonArena: the memory where the singletons of a World live.
 */

#include <swelter/registry.hpp>
#include <swelter/config.hpp>
#include <swelter/block.hpp>
#include <memory>
#include <new>
#include <concepts>
#include <type_traits>
#include <utility>
#include <vector>
#include <cstddef>

namespace Swelter
{
    /**
     * @brief Memory where the singletons of a World live.
     *
     * Builds each singleton in place and never moves it, so a pointer or reference to a singleton
     * stays valid for the whole life of the arena, even when more singletons are added.
     * - Singletons that fit (size up to detail::BLOCK_SIZE and alignment up to detail::BLOCK_ALIGN) are placed one
     *   after another in fixed-size blocks (detail::Block). A block never moves once allocated:
     *   when one is full a new one is added, and the free bytes left at the end of the old one are lost.
     * - Bigger or more aligned singletons get their own allocation with aligned `operator new`.
     *
     * Singletons can't be removed: they live until the arena is destroyed, which destroys them in
     * the reverse order of creation (a singleton may depend on an older one).
     * @note It only stores memory and destructors: finding a singleton by type is the World's job.
     * @warning Not thread-safe: two threads must not call allocate() at the same time.
     */
    class SingletonArena
    {
        public:
            /**
             * @brief Creates an empty arena. No memory is allocated until the first allocate().
             */
            SingletonArena() = default;

            /**
             * @brief Destroys every singleton, newest first, and frees the memory.
             */
            ~SingletonArena()
            {
                for (std::size_t i = entries.size(); i-- > 0; )
                {
                    entries[i].destroy(entries[i].ptr);
                    if(entries[i].extended)
                    {
                        ::operator delete(entries[i].ptr, std::align_val_t{entries[i].align});
                    }
                }
            }

            /**
             * @brief Builds a new @p T in the arena from @p values.
             *
             * The object is aligned to `alignof(T)` and never moves.
             * @tparam T Singleton type. cv-qualifiers and references are removed.
             * @tparam Ts Types of the constructor arguments.
             * @param values Arguments forwarded to the constructor of @p T.
             * @return Address of the new object, valid until the arena is destroyed.
             * @note It doesn't check whether a @p T already exists: every call builds a new object.
             */
            template<typename T, typename... Ts>
                requires (SingletonType<std::remove_cvref_t<T>> && std::constructible_from<std::remove_cvref_t<T>, Ts...>)
            std::remove_cvref_t<T>* allocate(Ts&&... values)
            {
                using U = std::remove_cvref_t<T>;

                constexpr std::size_t size  = sizeof(U);
                constexpr std::size_t align = alignof(U);

                const bool fits = size <= detail::BLOCK_SIZE && align <= detail::BLOCK_ALIGN;

                void* p = nullptr;

                if(fits)
                {
                    // First byte of the current block where an object with this alignment can start.
                    std::size_t start = detail::align_up(offset, align);

                    if(blocks.empty() || start + size > detail::BLOCK_SIZE)
                    {
                        // A new block starts at 0, which is aligned for anything up to BLOCK_ALIGN.
                        blocks.push_back(std::make_unique_for_overwrite<detail::Block>());
                        start = 0;
                    }

                    p = blocks.back()->data + start;
                    offset = start + size;
                }
                else
                {
                    p = ::operator new(size, std::align_val_t{align});
                }

                std::construct_at(static_cast<U*>(p), std::forward<Ts>(values)...);
                entries.push_back({p, [](void* q){ std::destroy_at(static_cast<U*>(q)); }, alignof(U), !fits});

                return static_cast<U*>(p);
            }

            /**
             * @brief Takes the singletons of @p other, which is left empty.
             *
             * The objects don't move (the blocks are on the heap), so their addresses stay valid.
             */
            SingletonArena(SingletonArena&&) = default;

            SingletonArena(const SingletonArena&) = delete;             ///< Not copyable: two arenas would destroy the same objects.
            SingletonArena& operator=(const SingletonArena&) = delete;  ///< Not copyable: two arenas would destroy the same objects.
            SingletonArena& operator=(SingletonArena&&) = delete;       ///< Deleted: it would free the blocks of this arena without destroying its singletons.

        private:
            /**
             * @brief What is needed to destroy one singleton and, if it has its own allocation, free it.
             */
            struct Entry
            {
                void* ptr;                  ///< Address of the object.
                void (*destroy)(void*);     ///< Calls the destructor of the real type. A lambda without captures, so no std::function.
                std::size_t align {1};      ///< Alignment used in operator new, needed to free it with the matching operator delete.
                bool extended {false};      ///< True if it has its own allocation instead of living in a block.
            };

            std::vector<std::unique_ptr<detail::Block>> blocks {};  ///< Allocated blocks. The vector may reallocate, the blocks never move.
            std::vector<Entry> entries {};                          ///< One entry per singleton, in order of creation.
            std::size_t offset {0};                                 ///< First free byte of the last block.
    };
} // namespace Swelter
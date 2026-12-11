#pragma once

/**
 * @file commandbuffer.hpp
 * @brief Command buffers: structural changes recorded while iterating and applied later.
 */

#include <swelter/config.hpp>
#include <swelter/archetype.hpp>
#include <swelter/registry.hpp>
#include <swelter/world.hpp>
#include <warning.hpp>
#include <memory>
#include <cstring>
#include <vector>
#include <cstddef>
#include <bit>
#include <cstdint>
#include <type_traits>
#include <utility>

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

            /**
             * @brief Takes the blocks of @p other. The blocks don't move, so the values built in them stay valid.
             * @param other Arena to move from. It is left without blocks, like a new one.
             */
            CommandArena(CommandArena&& other) noexcept
                : blocks(std::move(other.blocks)),
                  current(other.current),
                  offset(other.offset)
            {
                other.current = 0;
                other.offset = 0;
            }

            /**
             * @brief Frees the blocks of this arena and takes the ones of @p other.
             *
             * It doesn't destroy anything: the objects built in this arena must be destroyed before.
             * Self-assignment does nothing.
             * @param other Arena to move from. It is left without blocks, like a new one.
             * @return Reference to this arena.
             */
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

    /**
     * @brief Records structural changes to a World and applies them later in order.
     *
     * Structural operations (creating or destroying entities, adding or removing components)
     * invalidate iterators and are forbidden while iterating a query. A CommandBuffer defers
     * those changes: commands are recorded during iteration and executed sequentially when
     * apply() is called.
     *
     * Component values passed to create() and add() are constructed in an internal
     * detail::CommandArena and moved into the target archetype during apply(). Empty tag
     * components are tracked through the bundle ID without allocating storage in the arena.
     *
     * @note Non-copyable, move-only. Move-assigning a buffer with pending commands emits a warning and discards them.
     * @warning Must not outlive the World it references.
     * @warning Not thread-safe: each thread must record into its own buffer.
     */
    class CommandBuffer
    {
    private:
        /**
         * @brief Kind of deferred structural operation.
         */
        enum Operation : std::uint8_t
        {
            CREATE,  ///< Materialize a reserved entity and move its initial components.
            DESTROY, ///< Destroy an entity if it is still valid.
            ADD,     ///< Add or overwrite a bundle of components on a live entity.
            REMOVE   ///< Remove a bundle of components from a live entity.
        };

        /**
         * @brief Recorded structural command waiting to be applied.
         */
        struct Command
        {
            Operation op;            ///< Operation to execute.
            Entity entity;           ///< Target entity of the command.
            BundleId_t bundle;       ///< Bundle ID of the components involved (unused for DESTROY).
            std::size_t first_value; ///< Index of the first ValueRef in refs for this command.
            std::size_t value_count; ///< Number of non-tag component values stored in refs.
        };

        /**
         * @brief Reference to a single component value constructed in the arena.
         */
        struct ValueRef
        {
            CmpId_t id; ///< Global component ID.
            void* data; ///< Address of the constructed value inside the arena.
        };

    public:
        /**
         * @brief Creates an empty command buffer bound to @p world.
         *
         * Does not allocate arena memory until a non-tag component value is recorded.
         * @param world World where recorded commands will be applied.
         */
        explicit CommandBuffer(Swelter::World& world) noexcept :
            world(&world),
            commands(),
            refs(),
            arena()
        {
        }

        /**
         * @brief Moves @p other into a new command buffer.
         *
         * Transfers ownership of all pending commands, arena blocks, and the bound world pointer.
         * Arena blocks keep their addresses, so all recorded ValueRef pointers remain valid.
         * @p other is left empty, still bound to the same World, and can be reused.
         * @param other Command buffer to move from.
         */
        CommandBuffer(CommandBuffer&& other) noexcept :
            world(other.world),
            commands(std::move(other.commands)),
            refs(std::move(other.refs)),
            arena(std::move(other.arena))
        {
            other.commands.clear();
            other.refs.clear();
        }

        /**
         * @brief Move-assigns @p other into this command buffer.
         *
         * If this buffer has pending commands, emits a warning and calls discard() before
         * taking ownership of @p other's state. @p other is left empty, still bound to the
         * same World, and can be reused. Self-assignment is a no-op.
         * @param other Command buffer to move from.
         * @return Reference to this command buffer.
         */
        CommandBuffer& operator=(CommandBuffer&& other) noexcept
        {
            if (this != &other)
            {
                if (!commands.empty())
                {
                    debugWarning("CommandBuffer overwritten with pending commands");
                    discard();
                }

                world = other.world;
                commands = std::move(other.commands);
                refs = std::move(other.refs);
                arena = std::move(other.arena);

                other.commands.clear();
                other.refs.clear();
            }

            return *this;
        }

        /**
         * @brief Destroys the buffer, discarding any unapplied commands.
         *
         * Emits a warning if there are still pending commands, then calls discard()
         * to destroy arena values and release reserved entity IDs.
         */
        ~CommandBuffer()
        {
            if (!commands.empty())
            {
                debugWarning("CommandBuffer destroyed with pending commands");
            }
            discard();
        }

        /**
         * @brief Tells whether there are commands waiting to be applied.
         * @return True if nothing was recorded since the last apply() or discard().
         */
        bool empty() const noexcept
        {
            return commands.empty();
        }

        /**
         * @brief Discards all pending commands without applying them.
         *
         * Releases entity IDs reserved by pending create() calls, destroys every component
         * value constructed in the arena, and resets the internal buffers while keeping
         * the arena blocks allocated for reuse.
         */
        void discard()
        {
            for (Command& cmd : commands)
            {
                // The reserved entity may have been destroyed before (World::destroy accepts it):
                // releasing it again would put its index twice in the free list.
                if (cmd.op == CREATE && world->valid(cmd.entity))
                {
                    world->table.release(cmd.entity);
                }
            }
            for (ValueRef& ref : refs)
            {
                const ComponentInfo cmp_info = CmpRegistry::info(ref.id);
                cmp_info.destroy(ref.data);
            }

            commands.clear();
            refs.clear();
            arena.clear();
        }

        /**
         * @brief Records the creation of a new entity with the given components.
         *
         * Reserves an entity ID immediately in the world and constructs the non-tag
         * component values in the arena. The entity is valid() right away, but is not
         * placed in an archetype (not isLive()) until apply() runs.
         *
         * @tparam Ts Component types (cv/ref-qualified types are decayed).
         * @param values Initial values for the components.
         * @return Reserved entity handle, usable in subsequent commands of this buffer.
         */
        template<typename... Ts>
            requires((Component<std::remove_cvref_t<Ts>> && ...) && MP::is_unique_v<std::remove_cvref_t<Ts>...>)
        Entity create(Ts&& ...values)
        {
            Entity entity = world->reserveEntity(); // The entity will be created in the world when the command buffer is applied.
            Command& cmd = commands.emplace_back();
            cmd = { CREATE, entity, BundleRegistry::id<Ts...>(), refs.size(), 0 };

            ([&]() {
                using T = std::remove_cvref_t<Ts>;

                if constexpr (!std::is_empty_v<T>)
                {
                    ValueRef& ref = refs.emplace_back();
                    ref.data = arena.allocate(sizeof(T), alignof(T));
                    ref.id = CmpRegistry::id<T>();
                    std::construct_at(static_cast<T*>(ref.data), std::forward<Ts>(values));
                    ++cmd.value_count;
                }
            }(), ...);

            return entity;
        }

        /**
         * @brief Records the destruction of @p entity.
         *
         * If @p entity is no longer valid when apply() runs, raises a warning and does nothing.
         * @param entity Entity to destroy.
         */
        void destroy(Entity entity)
        {
            Command& cmd = commands.emplace_back();
            cmd = { DESTROY, entity, 0, 0, 0 };
        }

        /**
         * @brief Records adding (or overwriting) one or more components on @p entity.
         *
         * All components in the call are recorded as a single command (at most one
         * archetype move during apply()). If @p entity already has a component in @p Ts,
         * its value is move-assigned; otherwise it is moved into the new archetype.
         *
         * @tparam Ts Component types (cv/ref-qualified types are decayed).
         * @param entity Target entity. Must be live when apply() executes, or a warning
         *               is emitted and the recorded values are discarded.
         * @param values Component values to add or overwrite.
         */
        template<typename... Ts>
            requires((Component<std::remove_cvref_t<Ts>> && ...) && MP::is_unique_v<std::remove_cvref_t<Ts>...> && sizeof...(Ts) > 0)
        void add(const Entity entity, Ts&& ...values)
        {
            Command& cmd = commands.emplace_back();
            cmd = { ADD, entity, BundleRegistry::id<Ts...>(), refs.size(), 0 };

            ([&]() {
                using T = std::remove_cvref_t<Ts>;

                if constexpr (!std::is_empty_v<T>)
                {
                    ValueRef& ref = refs.emplace_back();
                    ref.data = arena.allocate(sizeof(T), alignof(T));
                    ref.id = CmpRegistry::id<T>();
                    std::construct_at(static_cast<T*>(ref.data), std::forward<Ts>(values));
                    ++cmd.value_count;
                }
            }(), ...);
        }

        /**
         * @brief Records the removal of one or more components from @p entity.
         *
         * All components in the call are removed in a single archetype move. If @p entity
         * is not live when apply() runs, raises a warning and does nothing.
         *
         * @tparam Ts Component types to remove.
         * @param entity Target entity.
         */
        template<typename... Ts>
            requires((Component<std::remove_cvref_t<Ts>> && ...) && MP::is_unique_v<std::remove_cvref_t<Ts>...> && sizeof...(Ts) > 0)
        void remove(const Entity entity)
        {
            Command& cmd = commands.emplace_back();
            cmd = { REMOVE, entity, BundleRegistry::id<Ts...>(), refs.size(), 0 };
        }

        /**
         * @brief Executes all recorded commands on the bound World in recording order.
         *
         * Moves component values from the arena into the target archetypes, destroys every
         * temporary value in the arena (including those belonging to skipped commands), and
         * clears the buffer while retaining arena blocks for reuse.
         *
         * @warning Must not be called while iterating a query on the bound world.
         */
        void apply();

        CommandBuffer(const CommandBuffer&) = delete;
        CommandBuffer& operator=(const CommandBuffer&) = delete;

    private:
        /**
         * @brief Destroys all arena-allocated component values belonging to @p cmd.
         * @param cmd Command whose recorded values must be destroyed.
         */
        void destroyValues(const Command& cmd)
        {
            for (std::size_t i{}; i < cmd.value_count; ++i)
            {
                const ValueRef& ref = refs[cmd.first_value + i];
                const ComponentInfo cmp_info = CmpRegistry::info(ref.id);
                cmp_info.destroy(ref.data);
            }
        }

        Swelter::World* world;        ///< World where the commands will be applied.
        std::vector<Command> commands; ///< Recorded commands in insertion order.
        std::vector<ValueRef> refs;    ///< References to non-tag component values stored in the arena.
        detail::CommandArena arena;    ///< Linear allocator holding the recorded component values.
    };

    inline void CommandBuffer::apply()
    {
        #ifdef HS_DEBUG_MODE
            debugAssertion(world->iterating == 0, "CommandBuffer::apply called in the middle of an iteration.");
        #endif
        for (const Command& cmd : commands)
        {
            switch (cmd.op)
            {
            case CREATE:
            {
                if (world->valid(cmd.entity))
                {
                    EntityLocation e_loc = world->materializeEntity(cmd.entity, cmd.bundle);
                    RowLocation loc = e_loc.location;
                    Archetype* arch = world->archetypes[e_loc.archetype].get();

                    for (std::size_t i{}; i < cmd.value_count; ++i)
                    {
                        const ValueRef& ref = refs[cmd.first_value + i];
                        const ComponentInfo cmp_info = CmpRegistry::info(ref.id);
                        if (cmp_info.trivially_copyable)
                        {
                            std::memcpy((static_cast<std::byte*>(arch->getColumn(loc.chunk_idx, arch->cmpIdToColumnId(ref.id))) + (loc.row * cmp_info.size)), ref.data, cmp_info.size);
                        }
                        else
                        {
                            cmp_info.move_construct((static_cast<std::byte*>(arch->getColumn(loc.chunk_idx, arch->cmpIdToColumnId(ref.id))) + (loc.row * cmp_info.size)), ref.data);
                        }
                        cmp_info.destroy(ref.data);
                    }
                }
                else
                {
                    // Arena build components need to be destroyed anyway.
                    debugWarning("CommandBuffer: create() called for an invalid entity");
                    destroyValues(cmd);
                }
                break;

            }
            case DESTROY:
            {
                if(world->valid(cmd.entity))
                {
                    world->destroy(cmd.entity);
                }
                else 
                {
                    debugWarning("CommandBuffer: destroy() called for an invalid entity");
                }
                break;
            }
            case ADD:
            {
                if (world->isLive(cmd.entity))
                {
                    EntityLocation prev_loc = world->table.location(cmd.entity);
                    EntityLocation e_loc = world->moveWithBundle(cmd.entity, cmd.bundle);

                    RowLocation loc = e_loc.location;
                    Archetype* arch = world->archetypes[e_loc.archetype].get();
                    Archetype* old_arch = world->archetypes[prev_loc.archetype].get();

                    for (std::size_t i{}; i < cmd.value_count; ++i)
                    {
                        const ValueRef& ref = refs[cmd.first_value + i];
                        const ComponentInfo cmp_info = CmpRegistry::info(ref.id);

                        void* dst = (static_cast<std::byte*>(arch->getColumn(loc.chunk_idx, arch->cmpIdToColumnId(ref.id))) + (loc.row * cmp_info.size));
                        if (old_arch->bitset.test(ref.id))
                        {
                            cmp_info.move_assign(dst, ref.data);

                        }
                        else if(cmp_info.trivially_copyable)
                        {
                            
                            std::memcpy(dst, ref.data, cmp_info.size);
                        }
                        else
                        {
                            cmp_info.move_construct(dst, ref.data);
                        }
                            
                        
                        cmp_info.destroy(ref.data);

                    }
                }
                else
                { 
                    // Arena build components need to be destroyed anyway.
                    debugWarning("CommandBuffer: add() called for an invalid entity"); 
                    destroyValues(cmd);

                }
                break;

            }
            case REMOVE:
            {
                if(world->isLive(cmd.entity))
                {
                    world->moveWithoutBundle(cmd.entity, cmd.bundle);
                }
                else
                {
                    debugWarning("CommandBuffer: remove() called for an invalid entity");
                }
                break;
            }

            }
        }
        commands.clear();
        refs.clear();
        arena.clear();
    }
} // namespace Swelter

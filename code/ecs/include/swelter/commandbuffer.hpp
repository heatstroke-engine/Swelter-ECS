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
    public:
		enum Operation : std::uint8_t
		{
			CREATE,
			DESTROY,
			ADD,
			REMOVE
		};

        struct Command
        {
            Operation op;
			Entity entity;
			BundleId_t bundle;
            std::size_t first_value;
			std::size_t value_count;
        };

		struct ValueRef
		{
			CmpId_t id;
			void* data;
		};

		CommandBuffer(Swelter::World& world) : 
            world(world),
			commands(),
            refs(),
			arena()
        {
        }

		~CommandBuffer()
		{
            if (!commands.empty())
            {
                warning("CommandBuffer destroyed with pending commands");
            }
			discard();
		}

        void discard()
        {
            for (Command& cmd : commands)
            {
                if (cmd.op == CREATE)
                {
                    world.table.release(cmd.entity);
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

        template<typename... Ts>
			requires(Component<std::remove_cvref_t<Ts>> && ...)
        Entity create(Ts&& ...values)
        {
			Entity entity = world.reserveEntity(); // The entity will be created in the world when the command buffer is applied.
            Command& cmd = commands.emplace_back();
            cmd = { CREATE, entity, BundleRegistry::id<Ts...>(), refs.size(), 0};

            ([&]() {
				using T = std::remove_cvref_t<Ts>;
                const ComponentInfo cmp_info = CmpRegistry::info<T>();
                if constexpr (!std::is_empty_v<T>) 
                {
                    ValueRef& ref = refs.emplace_back();
					ref.data = arena.allocate(cmp_info.size, cmp_info.align);
					ref.id = CmpRegistry::id<T>();
					std::construct_at(static_cast<T*>(ref.data), std::forward<Ts>(values));
                    ++cmd.value_count;
                }
                }(), ...);

            return entity;
        }

		void destroy(Entity entity)
		{
			Command& cmd = commands.emplace_back();
			cmd = { DESTROY, entity, 0, 0, 0 };
		}

        template<typename... Ts>
            requires(Component<std::remove_cvref_t<Ts>> && ...)
        void add(const Entity entity, Ts&& ...values)
        {
            Command& cmd = commands.emplace_back();
            cmd = { ADD, entity, BundleRegistry::id<Ts...>(), refs.size(), 0 };

            ([&]() {
                using T = std::remove_cvref_t<Ts>;
                const ComponentInfo cmp_info = CmpRegistry::info<T>();
                if constexpr (!std::is_empty_v<T>)
                {
                    ValueRef& ref = refs.emplace_back();
                    ref.data = arena.allocate(cmp_info.size, cmp_info.align);
					ref.id = CmpRegistry::id<T>();
                    std::construct_at(static_cast<T*>(ref.data), std::forward<Ts>(values));
                    ++cmd.value_count;
                }
                }(), ...);
        }

        template<typename... Ts>
            requires(Component<std::remove_cvref_t<Ts>> && ...)
        void remove(const Entity entity)
        {
            Command& cmd = commands.emplace_back();
            cmd = { REMOVE, entity, BundleRegistry::id<Ts...>(), refs.size(), 0 };
        }

        void apply();

		CommandBuffer(const CommandBuffer&) = delete;
		CommandBuffer& operator=(const CommandBuffer&) = delete;
        private:
			void destroyValues(const Command& cmd)
			{
                for (std::size_t i{}; i < cmd.value_count; ++i)
                {
                    const ValueRef& ref = refs[cmd.first_value + i];
                    const ComponentInfo cmp_info = CmpRegistry::info(ref.id);
                    cmp_info.destroy(ref.data);
                }
			}


			Swelter::World& world;   ///< World where the commands will be applied.
            std::vector<Command> commands;
			std::vector<ValueRef> refs;
			detail::CommandArena arena;   ///< Memory for the commands recorded in the buffer.

    };

    void inline CommandBuffer::apply()
    {
        for (const Command& cmd : commands)
        {
            switch (cmd.op)
            {
            case CREATE:
            {
				if (world.valid(cmd.entity))
				{
                    EntityLocation e_loc = world.materializeEntity(cmd.entity, cmd.bundle);
                    RowLocation loc = e_loc.location;
                    Archetype* arch = world.archetypes[e_loc.archetype].get();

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
                    warning("CommandBuffer: create() called for an invalid entity");
					destroyValues(cmd);
                }
                break;

            }
            case DESTROY:
            {
                if(world.valid(cmd.entity))
                {
                    world.destroy(cmd.entity);
                }
                break;
            }
            case ADD:
            {
                if (world.isLive(cmd.entity))
                {
                    EntityLocation prev_loc = world.table.location(cmd.entity);
                    EntityLocation e_loc = world.moveWithBundle(cmd.entity, cmd.bundle);

                    RowLocation loc = e_loc.location;
                    Archetype* arch = world.archetypes[e_loc.archetype].get();
                    Archetype* old_arch = world.archetypes[prev_loc.archetype].get();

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
				    warning("CommandBuffer: add() called for an invalid entity"); 
                    destroyValues(cmd);

                }
                break;

            }
            case REMOVE:
            {
                if(world.isLive(cmd.entity))
                {
                    world.moveWithoutBundle(cmd.entity, cmd.bundle);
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

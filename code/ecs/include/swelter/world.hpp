#pragma once

/**
 * @file world.hpp
 * @brief World: owns the entities, the archetypes and the archetype graph.
 */

#include <swelter/config.hpp>
#include <swelter/registry.hpp>
#include <swelter/archetype.hpp>
#include <swelter/entity_table.hpp>
#include <swelter/singletonarena.hpp>
#include <swelter/detail/meta.hpp>
#include <swelter/concurrency/jobsystem.hpp>
#include <swelter/concurrency/cpu.hpp>
#include <algorithm>
#include <iterator>
#include <vector>
#include <memory>
#include <ranges>
#include <unordered_map>
#include <atomic>
#include <mutex>

namespace Swelter
{
    // Forward declaration: World::query returns a Query, and Query reads the archetypes of the World (query.hpp)
    template<typename... Terms> requires (Component<detail::base_t<Terms>> && ...)
    class Query;

	class CommandBuffer;

    /**
     * @brief Container of entities and their components.
     *
     * Each entity lives in the archetype that matches its exact set of components.
     * Archetypes are linked in a graph: an edge says where an entity goes when a
     * component (or a bundle of components) is added or removed, so the hot path
     * follows an edge instead of searching. When there is no edge yet, the archetype
     * is found (or created) by its set of IDs in a map, and the edge is stored.
     *
     * Archetypes are never destroyed while the world is alive, so an archetype ID
     * stays valid. The root archetype (no components) always has ID 0.
     *
     * The world also keeps its singletons (at most one object of each type, outside the
     * archetypes) in a SingletonArena. They live until the world is destroyed and never move.
     * @warning Adding or removing components and destroying entities moves rows, so
     *          references returned by get() can stop being valid after those calls.
     *          References to singletons always stay valid.
     * @warning Not thread-safe.
     */
    class World
    {
        template<typename... Terms> requires (Component<detail::base_t<Terms>> && ...) friend class Query;

        friend class CommandBuffer;

        public:
            static const ArchetypeId_t ROOT_ARCHETYPE = 0U;     ///< Archetype without components, where every entity starts.

            /**
             * @brief Creates an empty world with only the root archetype (ID 0).
             *
             * If it is the first live World, it also starts the JobSystem (D-15): the user never
             * starts or stops the pool by hand.
             */
            World() :
                table(),
                archetypes(),
                cold_map(),
                singletons(),
                singleton_arena()
            {
                // The count and the start of the pool go under the same lock: otherwise two Worlds
                // created at the same time could both miss the 0 -> 1 step, or one could use the
                // pool while another is still starting it.
                {
                    std::lock_guard lock(pool_lifetime_mutex);
                    if(++n_worlds == 1)
                    {
                        // D-15: one worker per physical core except one, because the thread that
                        // waits for the jobs also runs them.
                        // TODO(#42, step 4): allow 0 workers. Until wait helps, 0 workers would hang it.
                        const std::uint32_t cores = System::getPhysicalCores();
                        JobSystem::initialize(cores > 1 ? cores - 1 : 1);
                    }
                }
                findOrCreateArchetype({});
            }

            /**
             * @brief Destroys the world, its entities, archetypes and singletons.
             *
             * If it is the last live World, it first stops the JobSystem (D-15): the pending jobs
             * run and the workers are joined. This happens in the body of the destructor, before
             * the members are destroyed, so no job can still be using the chunks of this World.
             * @warning The jobs of this World must be finished (wait) before destroying it when
             *          other Worlds are still alive: then the pool is not stopped here.
             */
            ~World()
            {
                // Same lock as in the constructor: a World destroyed while another one is created
                // must not stop the pool that the new one has just counted on.
                {
                    std::lock_guard lock(pool_lifetime_mutex);
                    if(--n_worlds == 0)
                    {
                        JobSystem::shutdown();
                    }
                }
            }

            /**
             * @brief Creates an entity with the given components.
             *
             * The destination is found by following the edge of the bundle @p Ts from the
             * root archetype, so only the first call with a set of types searches or creates
             * the archetype. The order of the arguments doesn't matter: every order leads to
             * the same archetype. rvalues are moved and lvalues are copied. With no arguments
             * the entity lives in the root archetype.
             *
             * The edge already knows the column of each argument (BundleEdge::columns), so
             * the components are written without looking up their columns.
             * @tparam Ts Component types. cv-qualifiers and references are ignored.
             * @param values Initial value of each component.
             * @return The new entity.
             * @pre No type is repeated (checked at compile time).
             */
            template<typename... Ts>
                requires (Component<std::remove_cvref_t<Ts>> && ...)
            Entity create(Ts&&... values)
            {
                #if SWELTER_DEBUG
                SWELTER_ASSERT(iterating == 0, "Structural change while iterating: use a CommandBuffer");
                #endif
                static_assert(detail::is_unique_v<std::remove_cvref_t<Ts>...>);

                Entity new_e = table.reserve();

                const BundleEdge& edge = bundleAddEdge(ROOT_ARCHETYPE, BundleRegistry::id<Ts...>());
                SWELTER_ASSERT(edge.columns.size() == sizeof...(Ts));

                const ArchetypeId_t dst = edge.target;
                [[maybe_unused]] const std::uint32_t* columns = edge.columns.data();
                [[maybe_unused]] Archetype* arch = archetypes[dst].get();
                [[maybe_unused]] const RowLocation loc = placeEntity(new_e, dst);

                // k is the position of each argument in Ts, the same as in BundleEdge::columns
                [[maybe_unused]] std::size_t k{};
                ([&]() {
                    using U = std::remove_cvref_t<Ts>;

                    if constexpr (!std::is_empty_v<U>) {
                        std::construct_at(static_cast<U*>(arch->getColumn(loc.chunk_idx, columns[k])) + loc.row, std::forward<Ts>(values));
                    }
                    ++k;
                }(), ...);

                return new_e;
            }

            /**
             * @brief Destroys an entity and all its components.
             *
             * The last row of its archetype fills the hole, and the location of the
             * moved entity is updated. The index is released with the next generation,
             * so old copies of @p e are no longer valid().
             * @param e Entity to destroy.
             * @pre @p e is alive. Otherwise it is reported by SWELTER_RUN_TIME_ASSERT and nothing is done.
             * @warning References returned by get() for other entities of the same archetype can stop being valid.
             */
            void destroy(const Entity& e)
            {
                #if SWELTER_DEBUG
                SWELTER_ASSERT(iterating == 0, "Structural change while iterating: use a CommandBuffer");
                #endif

                if(SWELTER_RUN_TIME_ASSERT(table.isAlive(e)))
                {
                    if(table.isPlaced(e))
                    {
                        EntityLocation loc = table.location(e);
                        std::optional<Entity> moved_e = archetypes[loc.archetype]->removeRow(loc.location.chunk_idx,loc.location.row);
                        if(moved_e)
                        {
                            table.place(*moved_e,loc.archetype,{loc.location.chunk_idx,loc.location.row});
                        }
                    }
                    table.release(e);
                }
            }

            /**
             * @brief Checks whether an entity is alive in this world.
             * @param e Entity to check.
             * @return true if @p e was created and not destroyed (its generation matches).
             */
            bool valid(const Entity e) const noexcept
            {
                return table.isAlive(e);
            }

            /**
             * @brief Checks whether an entity is alive and placed in this world.
             * @param e Entity to check.
             * @return true if @p e was created and not destroyed (its generation matches) and is placed.
             */
            bool isLive(const Entity e) const noexcept
            {
                return table.isAlive(e) && table.isPlaced(e);
            }

            /**
             * @brief Access to a component of an entity.
             * @tparam T Component type. Must not be a tag (checked at compile time).
             * @param e Entity.
             * @return Reference to the component, inside its chunk.
             * @pre @p e is alive and has @p T.
             * @warning The reference stops being valid after add(), remove() or destroy()
             *          of an entity of the same archetype.
             */
            template<Component T>
            T& get(const Entity& e)
            {
                static_assert(!std::is_empty_v<T>);
                SWELTER_ASSERT(table.isAlive(e));

                EntityLocation loc = table.location(e);
                SWELTER_ASSERT(loc.archetype != INVALID_ARCHETYPE);

                Archetype* arch = archetypes[loc.archetype].get();

                return *(arch->getColumn<T>(loc.location.chunk_idx) + loc.location.row);
            }

            /**
             * @brief Read-only access to a component of an entity.
             * @copydetails get(const Entity&)
             */
            template<Component T>
            const T& get(const Entity& e) const
            {
                static_assert(!std::is_empty_v<T>);
                SWELTER_ASSERT(table.isAlive(e));

                EntityLocation loc = table.location(e);
                SWELTER_ASSERT(loc.archetype != INVALID_ARCHETYPE);

                Archetype* arch = archetypes[loc.archetype].get();
                
                return *(arch->getColumn<T>(loc.location.chunk_idx) + loc.location.row);
            }

            /**
             * @brief Checks whether an entity has a component.
             *
             * Works with tags too.
             * @tparam T Component type.
             * @param e Entity.
             * @return true if the archetype of @p e has @p T.
             * @pre @p e is alive.
             */
            template<Component T>
            bool has(const Entity& e) const
            {
                SWELTER_ASSERT(table.isAlive(e));

                EntityLocation loc = table.location(e);
                SWELTER_ASSERT(loc.archetype != INVALID_ARCHETYPE);

                Archetype* arch = archetypes[loc.archetype].get();

                return arch->bitset.test(CmpRegistry::id<T>());
            }

            /**
             * @brief Adds one or more components to an entity with a single move.
             *
             * The destination is found by following the edge of the bundle @p Ts, so there
             * are no intermediate archetypes. The components can overlap with the ones the
             * entity already has: those are overwritten and the rest are constructed. If it
             * already has all of them, the entity doesn't move and only the values change.
             * Tags it already has are left as they are.
             *
             * Overwriting assigns the new value when the type allows it, so types like
             * std::string can reuse their memory. Types that can't be assigned (for example,
             * with const or reference members) are destroyed and constructed again in place.
             * @tparam Ts Component types. cv-qualifiers and references are ignored.
             * @param e Entity.
             * @param values Value of each component: rvalues are moved and lvalues are copied.
             * @pre @p e is alive. No type is repeated (checked at compile time).
             * @warning References returned by get() can stop being valid.
             */
            template<typename... Ts> requires (sizeof...(Ts) > 0 && (Component<std::remove_cvref_t<Ts>> && ...))
            void add(const Entity e, Ts&&... values)
            {
                #if SWELTER_DEBUG
                SWELTER_ASSERT(iterating == 0, "Structural change while iterating: use a CommandBuffer");
                #endif

                static_assert(detail::is_unique_v<std::remove_cvref_t<Ts>...>);
                SWELTER_ASSERT(isLive(e));

                const EntityLocation e_loc = table.location(e);
                const ArchetypeId_t src = e_loc.archetype;

                // The edge knows, for each argument, its column in the destination and whether
                // the source already had it (BundleEdge::columns and BundleEdge::in_source)
                const BundleEdge& edge = bundleAddEdge(src, BundleRegistry::id<Ts...>());
                SWELTER_ASSERT(edge.columns.size() == sizeof...(Ts) && edge.in_source.size() == sizeof...(Ts));

                const ArchetypeId_t dst = edge.target;
                const std::uint32_t* columns = edge.columns.data();
                const std::uint8_t* in_source = edge.in_source.data();
                const RowLocation loc = src != dst ? moveEntity(e, dst) : e_loc.location;
                Archetype* dst_arch = archetypes[dst].get();

                // k is the position of each argument in Ts, the same as in the vectors of the edge
                std::size_t k{};
                ([&]() {
                    using U = std::remove_cvref_t<Ts>;

                    if constexpr (!std::is_empty_v<U>)
                    {
                        U* p = static_cast<U*>(dst_arch->getColumn(loc.chunk_idx, columns[k])) + loc.row;

                        if(in_source[k] != 0)
                        {
                            if constexpr (std::is_assignable_v<U&, Ts&&>)
                            {
                                *p = std::forward<Ts>(values);
                            }
                            else
                            {
                                SWELTER_ASSERT(static_cast<const void*>(p) != static_cast<const void*>(std::addressof(values)));
                                std::destroy_at(p);
                                std::construct_at(p, std::forward<Ts>(values));
                            }
                        }
                        else
                        {
                            std::construct_at(p,std::forward<Ts>(values));
                        }
                    }
                    ++k;
                }(), ...);

            }

            /**
             * @brief Removes one or more components from an entity with a single move.
             *
             * The destination is found by following the edge of the bundle @p Ts. The removed
             * components are destroyed. The ones the entity doesn't have are ignored; if it
             * has none of them, nothing is done and a warning is logged.
             * @tparam Ts Component types. cv-qualifiers and references are ignored.
             * @param e Entity.
             * @pre @p e is alive. No type is repeated (checked at compile time).
             * @warning References returned by get() can stop being valid.
             */
            template<typename... Ts> requires (sizeof...(Ts) > 0 && (Component<std::remove_cvref_t<Ts>> && ...))
            void remove(const Entity e)
            {
                #if SWELTER_DEBUG
                SWELTER_ASSERT(iterating == 0, "Structural change while iterating: use a CommandBuffer");
                #endif

                static_assert(detail::is_unique_v<std::remove_cvref_t<Ts>...>);
                SWELTER_ASSERT(isLive(e));

                moveWithoutBundle(e, BundleRegistry::id<Ts...>());
            }

            /**
             * @brief Creates a query over this world.
             *
             * Finds every archetype that already matches, so it costs O(archetypes): create the
             * query once and keep it, instead of calling this on every run.
             * @code
             * auto q = world.query<Position, const Velocity, With<TPlayer>, Without<TDead>>();
             * @endcode
             * @tparam Ts Query terms: `T`, `const T`, `With<T>` and `Without<T>` (see Query).
             * @return The query, by value.
             * @note Needs query.hpp, which swelter.hpp already includes.
             */
            template<typename... Ts>
            Query<Ts...> query()
            {
                return Query<Ts...>(*this);
            }

            /**
             * @brief Creates the singleton @p T of this world from @p values.
             *
             * The object is built in place in the singleton arena and lives until the world is
             * destroyed: it can't be removed. Its address never changes, even when more singletons are added.
             * @code
             * world.emplaceSingleton<Time>();
             * world.emplaceSingleton<MapGrid>(256, 256);
             * @endcode
             * @tparam T Singleton type. cv-qualifiers and references are removed.
             * @tparam Ts Types of the constructor arguments.
             * @param values Arguments forwarded to the constructor of @p T.
             * @return The new singleton.
             * @pre This world doesn't have a @p T yet (checked only in debug).
             * @warning Creating a singleton while systems are running is the caller's responsibility:
             *          a system that declares @p T must find it already created when it runs.
             */
            template<typename T, typename... Ts>
                requires (SingletonType<std::remove_cvref_t<T>> && std::constructible_from<std::remove_cvref_t<T>, Ts...>)
            std::remove_cvref_t<T>& emplaceSingleton(Ts&&... values)
            {
                using U = std::remove_cvref_t<T>;
                SingletonId_t id = SingletonRegistry::id<U>();
                SWELTER_ASSERT(id >= singletons.size() || singletons[id] == nullptr, "Singleton already registered.");

                singletons.resize(SingletonRegistry::count());

                U* p = singleton_arena.allocate<U>(std::forward<Ts>(values)...);
                singletons[id] = p;

                return *p;
            }

            /**
             * @brief Returns the singleton @p T of this world.
             *
             * For code outside the systems (initialization, main loop, tests). A system should
             * declare its singletons with `Singleton<T>` in Schedule::add and receive them as
             * parameters, so the Schedule knows what it reads and writes.
             * @tparam T Singleton type. `const T` gives a read-only reference.
             * @return Reference to the singleton, valid until the world is destroyed.
             * @pre This world has a @p T, created with emplaceSingleton() (checked only in debug).
             */
            template<typename T>
                requires SingletonType<std::remove_cvref_t<T>>
            std::remove_reference_t<T>& getSingleton()
            {
                using U = std::remove_cvref_t<T>;
                SingletonId_t id = SingletonRegistry::id<U>();
                SWELTER_ASSERT(id < singletons.size() && singletons[id] != nullptr, "Trying to get non registered singleton.");

                return *static_cast<U*>(singletons[id]);
            }

            /**
             * @brief Returns the singleton @p T of a const world, read-only.
             * @tparam T Singleton type.
             * @return Const reference to the singleton, valid until the world is destroyed.
             * @pre This world has a @p T, created with emplaceSingleton() (checked only in debug).
             */
            template<typename T>
                requires SingletonType<std::remove_cvref_t<T>>
            const std::remove_reference_t<T>& getSingleton() const
            {
                using U = std::remove_cvref_t<T>;
                SingletonId_t id = SingletonRegistry::id<U>();
                SWELTER_ASSERT(id < singletons.size() && singletons[id] != nullptr, "Trying to get non registered singleton.");

                return *static_cast<U*>(singletons[id]);
            }

            #if SWELTER_DEBUG
                /**
                 * @brief Test only: number of archetypes, including the root one.
                 *
                 * Only available in debug builds.
                 */
                std::size_t debugArchetypeCount() const noexcept
                {
                    return archetypes.size();
                }

                /**
                 * @brief Test only: read-only access to an archetype.
                 *
                 * Only available in debug builds.
                 * @param id Archetype ID.
                 * @pre `id < debugArchetypeCount()`.
                 */
                const Archetype& debugArchetype(const ArchetypeId_t id) const noexcept
                {
                    return *archetypes[id];
                }

                /**
                 * @brief Test only: archetype where a placed entity lives.
                 *
                 * Only available in debug builds.
                 * @param e Live and placed entity.
                 */
                ArchetypeId_t debugArchetypeOf(const Entity& e) const noexcept
                {
                    return table.location(e).archetype;
                }

                /**
                 * @brief Test only: exposes findOrCreateArchetype.
                 *
                 * Only available in debug builds.
                 */
                ArchetypeId_t debugFindOrCreateArchetype(const std::vector<CmpId_t>& sorted_ids)
                {
                    return findOrCreateArchetype(sorted_ids);
                }

                /**
                 * @brief Test only: exposes archetypeWith.
                 *
                 * Only available in debug builds.
                 */
                ArchetypeId_t debugArchetypeWith(const ArchetypeId_t src, const CmpId_t id)
                {
                    return archetypeWith(src, id);
                }

                /**
                 * @brief Test only: exposes archetypeWithout.
                 *
                 * Only available in debug builds.
                 */
                ArchetypeId_t debugArchetypeWithout(const ArchetypeId_t src, const CmpId_t id)
                {
                    return archetypeWithout(src, id);
                }

                /**
                 * @brief Test only: exposes archetypeWithBundle.
                 *
                 * Only available in debug builds.
                 */
                ArchetypeId_t debugArchetypeWithBundle(const ArchetypeId_t src, const BundleId_t id)
                {
                    return archetypeWithBundle(src, id);
                }

                /**
                 * @brief Test only: exposes archetypeWithoutBundle.
                 *
                 * Only available in debug builds.
                 */
                ArchetypeId_t debugArchetypeWithoutBundle(const ArchetypeId_t src, const BundleId_t id)
                {
                    return archetypeWithoutBundle(src, id);
                }
            #endif


            // A world can't be copied or moved
            World(const World&) = delete;
            World(World&&) = delete;
            World& operator=(const World&) = delete;
            World& operator=(World&&) = delete;

        private:
            
            #if SWELTER_DEBUG
                std::atomic<std::uint16_t> iterating{0}; ///< Active query iterations. Structural changes assert this is 0.
            #endif
            
            /**
             * @brief Reserves an entity ID in the table without placing it in an archetype.
             *
             * Used by CommandBuffer::create() so the entity is valid() immediately while its
             * placement is deferred until materializeEntity() runs during apply().
             * @return Reserved entity handle (valid(), but not isLive()).
             */
            Entity reserveEntity()
            {
                return table.reserve();
            }

            /**
             * @brief Places a reserved entity into the archetype of bundle @p b_id.
             *
             * Follows the bundle add edge from ROOT_ARCHETYPE, allocates a row and updates
             * the entity table.
             * @param e Alive, unplaced entity previously obtained from reserveEntity().
             * @param b_id Bundle ID of the entity's initial components.
             * @return Archetype and row location assigned to @p e.
             * @pre @p e is alive and not yet placed (checked in debug).
             * @warning Non-tag components in the new row are left unconstructed; the caller
             *          must construct them.
             */
            EntityLocation materializeEntity(const Entity e, const BundleId_t b_id)
            {
                SWELTER_ASSERT(table.isAlive(e) && !table.isPlaced(e));

                const ArchetypeId_t destination = archetypeWithBundle(ROOT_ARCHETYPE, b_id);

                return {destination, placeEntity(e, destination)};
            }

            /**
             * @brief Adds a row for a reserved entity in archetype @p dst and updates the entity table.
             * @param e Alive, unplaced entity.
             * @param dst Archetype where it is placed.
             * @return Location of its new row.
             * @pre @p e is alive and not yet placed (checked in debug).
             * @warning Non-tag components in the new row are left unconstructed; the caller
             *          must construct them.
             */
            RowLocation placeEntity(const Entity e, const ArchetypeId_t dst)
            {
                SWELTER_ASSERT(table.isAlive(e) && !table.isPlaced(e));

                const RowLocation loc = archetypes[dst]->addRow(e);
                table.place(e, dst, loc);

                return loc;
            }

            /**
             * @brief Moves a placed entity to the archetype reached by adding bundle @p b_id.
             *
             * If the entity already has every component in @p b_id, it stays in its current
             * archetype and row (no move is performed and no warning is emitted, since
             * overwriting existing components is valid).
             * @param e Live and placed entity.
             * @param b_id Bundle ID of the components to add.
             * @return Resulting archetype and row location of @p e.
             * @warning Any newly added non-tag components are left unconstructed; the caller
             *          must construct them (and assign/overwrite those already present).
             */
            EntityLocation moveWithBundle(const Entity e, const BundleId_t b_id)
            {
                const EntityLocation e_loc = table.location(e);

                const ArchetypeId_t src = e_loc.archetype;
                const ArchetypeId_t dst = archetypeWithBundle(src, b_id);

                const RowLocation loc = src != dst ? moveEntity(e,dst) : e_loc.location;

                return {dst, loc};
                
            }

            /**
             * @brief Moves a placed entity to the archetype reached by removing bundle @p b_id.
             *
             * Removed components are destroyed during moveEntity(). If the entity has none
             * of the components in @p b_id, it does not move and a warning is logged.
             * @param e Live and placed entity.
             * @param b_id Bundle ID of the components to remove.
             * @return Resulting archetype and row location of @p e.
             */
            EntityLocation moveWithoutBundle(const Entity e, const BundleId_t b_id)
            {
                EntityLocation e_loc = table.location(e);
                RowLocation loc = e_loc.location;

                const ArchetypeId_t src = e_loc.archetype;
                const ArchetypeId_t dst = archetypeWithoutBundle(src, b_id);

                if(dst == src)
                {
                    SWELTER_WARN("Removing non present/s CMP/s");
                }
                else
                {
                    loc = moveEntity(e, dst);
                }

                return {dst, loc};
            }


            /**
             * @brief Moves an entity from its archetype to @p dst.
             *
             * Walks the sorted IDs of both archetypes at the same time (like a merge):
             * - in both: the component is moved (memcpy if trivially copyable, move + destroy otherwise);
             * - only in the source: the component is destroyed;
             * - only in the destination: nothing, the caller must construct it.
             *
             * The row in @p dst is added first.
             * Then the hole in the source is filled with fillHole() (its components are
             * already moved or destroyed) and both entities are updated in the table:
             * @p e and the one moved into the hole, if any.
             * @param e Live and placed entity.
             * @param dst Destination archetype.
             * @return Location of the new row of @p e in @p dst.
             * @pre @p dst is not the current archetype of @p e.
             * @warning The components that are only in @p dst are left unconstructed.
             */
            RowLocation moveEntity(const Entity e, const ArchetypeId_t dst)
            {
                SWELTER_ASSERT(table.isAlive(e));
                EntityLocation src_loc = table.location(e);
                SWELTER_ASSERT(dst != src_loc.archetype);

                RowLocation dst_loc = archetypes[dst]->addRow(e);

                const std::vector<CmpId_t>& src_ids = archetypes[src_loc.archetype]->ids; 
                const std::vector<CmpId_t>& dst_ids = archetypes[dst]->ids; 

                std::size_t i {};
                std::size_t j {};
                while(i < src_ids.size())
                {
                    const CmpId_t src_id = src_ids[i];
                    const ComponentInfo src_info = archetypes[src_loc.archetype]->cmps_info[i];
                    void* from = static_cast<std::byte*>(archetypes[src_loc.archetype]->getColumn(src_loc.location.chunk_idx, i)) + src_loc.location.row * src_info.size;

                    const CmpId_t dst_id = j == dst_ids.size() ?  MAX_COMPONENTS : dst_ids[j];
                    
                    if(src_id == dst_id)
                    {
                        if(!src_info.is_empty)
                        {

                            const ComponentInfo dst_info =  archetypes[dst]->cmps_info[j];   
                            void* to = static_cast<std::byte*>(archetypes[dst]->getColumn(dst_loc.chunk_idx, j)) + dst_loc.row * dst_info.size;

                            if(src_info.trivially_copyable)
                            {
                                std::memcpy(to,from,dst_info.size);
                            }
                            else
                            {
                                dst_info.move_construct(to,from);
                                src_info.destroy(from);
                            }
                        }
                        ++i;
                        ++j;
                    }
                    else if(dst_id < src_id)
                    {
                        ++j;
                    }
                    else{
                        if(!src_info.trivially_copyable && !src_info.is_empty)
                        {
                            src_info.destroy(from);
                        }
                        ++i;
                    }

                }
                std::optional<Entity> moved = archetypes[src_loc.archetype]->fillHole(src_loc.location.chunk_idx, src_loc.location.row);
                if(moved)
                {
                    table.place(*moved, src_loc.archetype, src_loc.location);
                }
                table.place(e, dst, dst_loc);

                return dst_loc;
            }

            /**
             * @brief Cold path: finds the archetype of a set of IDs, creating it if it doesn't exist.
             *
             * The key of the map is the bitset of the IDs, which is unique for each set.
             * @param sorted_ids Component IDs, sorted and without repeats.
             * @return ID of the archetype.
             */
            ArchetypeId_t findOrCreateArchetype(const std::vector<CmpId_t>& sorted_ids)
            {
                ArchetypeId_t ret = INVALID_ARCHETYPE;

                std::bitset<MAX_COMPONENTS> ids_bitset = buildBitSet(sorted_ids);

                auto it = cold_map.find(ids_bitset);

                if(it == cold_map.end())
                {
                    archetypes.emplace_back(std::make_unique<Archetype>(sorted_ids,ids_bitset));
                    ret = static_cast<ArchetypeId_t>(archetypes.size() - 1);
                    cold_map.emplace(ids_bitset, ret);
                }
                else
                {
                    ret = it->second;
                }

                return ret;
            }

            /**
             * @brief Archetype reached by adding component @p id to @p src.
             *
             * Follows the add edge of @p src if there is one. Otherwise it gets the archetype
             * from findOrCreateArchetype() and stores the edge in both directions: add in
             * @p src and remove in the destination.
             * @param src Source archetype.
             * @param id Component ID.
             * @return Destination archetype, or @p src if it already has @p id (no edge is stored).
             */
            ArchetypeId_t archetypeWith(const ArchetypeId_t src, const CmpId_t id)
            {
                SWELTER_ASSERT(src < archetypes.size());
                
                ArchetypeId_t dst = INVALID_ARCHETYPE;

                Archetype* src_arch = archetypes[src].get();
                if (src_arch->bitset.test(id))
                {
                    return src;
                }
                std::vector<Edge>& add = src_arch->add_edges;

                const auto it = std::ranges::find_if(add, [id](const Edge& e){ return e.id == id; });

                dst = (it == add.end()) ? INVALID_ARCHETYPE : it->target;

                if(dst == INVALID_ARCHETYPE)
                {
                    std::vector<CmpId_t> new_ids;
                    new_ids.reserve(src_arch->ids.size() + 1);

                    std::ranges::set_union(src_arch->ids,std::views::single(id),std::back_inserter(new_ids));
                    dst = findOrCreateArchetype(new_ids);       // If archetypes stops holding unique_ptr, a reallocation could invalidate src_arch.
                    Archetype* dst_arch = archetypes[dst].get();

                    src_arch->add_edges.push_back(Edge{id, dst});
                    dst_arch->remove_edges.push_back(Edge{id, src});
                }

                return dst;
            }

            /**
             * @brief Archetype reached by removing component @p id from @p src.
             *
             * Same as archetypeWith(), with the edges in the other direction.
             * @param src Source archetype.
             * @param id Component ID.
             * @return Destination archetype, or @p src if it doesn't have @p id (no edge is stored).
             */
            ArchetypeId_t archetypeWithout(const ArchetypeId_t src, const CmpId_t id)
            {
                SWELTER_ASSERT(src < archetypes.size());
                
                ArchetypeId_t dst = INVALID_ARCHETYPE;

                Archetype* src_arch = archetypes[src].get();
                if (!src_arch->bitset.test(id))
                {
                    return src;
                }
                std::vector<Edge>& remove = src_arch->remove_edges;

                const auto it = std::ranges::find_if(remove, [id](const Edge& e){ return e.id == id; });

                dst = (it == remove.end()) ? INVALID_ARCHETYPE : it->target;

                if(dst == INVALID_ARCHETYPE)
                {
                    std::vector<CmpId_t> new_ids;
                    new_ids.reserve(src_arch->ids.size() - 1);

                    std::ranges::set_difference(src_arch->ids,std::views::single(id),std::back_inserter(new_ids));
                    dst = findOrCreateArchetype(new_ids);       // If archetypes stops holding unique_ptr, a reallocation could invalidate src_arch.
                    Archetype* dst_arch = archetypes[dst].get();

                    src_arch->remove_edges.push_back(Edge{id, dst});
                    dst_arch->add_edges.push_back(Edge{id, src});
                }

                return dst;
            }

            /**
             * @brief Archetype reached by adding every component of bundle @p id to @p src.
             *
             * Follows the bundle add edge of @p src if there is one. Otherwise it gets the
             * archetype of the union of both sets of IDs and stores only that edge: the
             * inverse is not stored, because removing the bundle doesn't always go back to
             * @p src (`{A} + {A,B} = {A,B}`, but `{A,B} - {A,B} = {}`).
             * @param src Source archetype.
             * @param id Bundle ID.
             * @return Destination archetype. It is @p src if it already has the whole bundle.
             */
            ArchetypeId_t archetypeWithBundle(const ArchetypeId_t src, const BundleId_t id)
            {
                return bundleAddEdge(src, id).target;
            }

            /**
             * @brief Add edge of bundle @p id from @p src, created the first time.
             *
             * When the edge is created, it also stores, for each component of the bundle, its
             * column in the destination (BundleEdge::columns) and whether @p src already has it
             * (BundleEdge::in_source), so this is the only place that looks them up.
             * @param src Source archetype.
             * @param id Bundle ID.
             * @return The edge. Its target is @p src if it already has the whole bundle.
             * @warning The reference stops being valid when a new bundle add edge is stored in
             *          @p src. The data() of BundleEdge::columns and BundleEdge::in_source keeps
             *          its address, because a vector does not move its elements' memory when
             *          it is moved.
             */
            const BundleEdge& bundleAddEdge(const ArchetypeId_t src, const BundleId_t id)
            {
                SWELTER_ASSERT(src < archetypes.size());

                Archetype* src_arch = archetypes[src].get();
                std::vector<BundleEdge>& add = src_arch->bundle_add_edges;

                const auto it = std::ranges::find_if(add, [id](const BundleEdge& e){ return e.id == id; });

                if(it != add.end())
                {
                    return *it;
                }

                std::vector<CmpId_t> new_ids;
                const std::vector<CmpId_t>& cmps_ids = BundleRegistry::ids(id);
                new_ids.reserve(src_arch->ids.size() + cmps_ids.size());

                std::ranges::set_union(src_arch->ids, cmps_ids, std::back_inserter(new_ids));
                const ArchetypeId_t dst = findOrCreateArchetype(new_ids);       // If archetypes stops holding unique_ptr, a reallocation could invalidate src_arch.
                const Archetype* dst_arch = archetypes[dst].get();

                // For each component of the bundle, in the order of its types: its column in the
                // destination and whether the source already had it
                const std::vector<CmpId_t>& declared = BundleRegistry::declaredIds(id);
                std::vector<std::uint32_t> columns;
                std::vector<std::uint8_t> in_source;
                columns.reserve(declared.size());
                in_source.reserve(declared.size());
                for(const CmpId_t cmp_id : declared)
                {
                    columns.push_back(static_cast<std::uint32_t>(dst_arch->cmpIdToColumnId(cmp_id)));
                    in_source.push_back(src_arch->bitset.test(cmp_id) ? 1 : 0);
                }

                return add.emplace_back(BundleEdge{id, dst, std::move(columns), std::move(in_source)});
            }

            /**
             * @brief Archetype reached by removing every component of bundle @p id from @p src.
             *
             * Same as archetypeWithBundle(), with the difference of both sets of IDs. The
             * components of the bundle that @p src doesn't have are ignored. Only this
             * edge is stored, not the inverse.
             * @param src Source archetype.
             * @param id Bundle ID.
             * @return Destination archetype. It is @p src if it has none of the components.
             */
            ArchetypeId_t archetypeWithoutBundle(const ArchetypeId_t src, const BundleId_t id)
            {
                SWELTER_ASSERT(src < archetypes.size());
                
                ArchetypeId_t dst = INVALID_ARCHETYPE;

                Archetype* src_arch = archetypes[src].get();

                std::vector<BundleEdge>& remove = src_arch->bundle_remove_edges;

                const auto it = std::ranges::find_if(remove, [id](const BundleEdge& e){ return e.id == id; });

                dst = (it == remove.end()) ? INVALID_ARCHETYPE : it->target;

                if(dst == INVALID_ARCHETYPE)
                {
                    std::vector<CmpId_t> new_ids;
                    const std::vector<CmpId_t>& cmps_ids = BundleRegistry::ids(id);

                    new_ids.reserve(src_arch->ids.size());

                    std::ranges::set_difference(src_arch->ids,cmps_ids,std::back_inserter(new_ids));
                    dst = findOrCreateArchetype(new_ids);       // If archetypes stops holding unique_ptr, a reallocation could invalidate src_arch.

                    src_arch->bundle_remove_edges.push_back(BundleEdge{id, dst, {}, {}});
                }

                return dst;
            }

            EntityTable table{};                                                        ///< Generation and location of every entity.
            std::vector<std::unique_ptr<Archetype> > archetypes{};                      ///< All archetypes, indexed by ID. unique_ptr keeps their address stable when the vector grows.
            std::unordered_map<std::bitset<MAX_COMPONENTS>, ArchetypeId_t> cold_map;    ///< Cold path: archetype of each set of IDs, used when there is no edge.
            std::vector<void*> singletons{};                                            ///< Address of each singleton, indexed by its SingletonRegistry ID. nullptr if it doesn't exist in this World.
            SingletonArena singleton_arena{};                                           ///< Memory of the singletons. Destroys them when the World is destroyed.

            // Lifetime of the JobSystem (D-15). Shared by every World, so both are static.
            // n_worlds is only read or written with pool_lifetime_mutex locked.
            inline static std::mutex pool_lifetime_mutex;                               ///< Protects n_worlds and the start and stop of the JobSystem.
            inline static std::uint32_t n_worlds{0};                                    ///< Live Worlds. 0 -> 1 starts the JobSystem, 1 -> 0 stops it.
    };
} // namespace Swelter
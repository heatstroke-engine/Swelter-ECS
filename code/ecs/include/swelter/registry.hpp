#pragma once

/**
 * @file registry.hpp
 * @brief Component and bundle registries: runtime IDs and type-erased component information.
 */

#include <swelter/config.hpp>
#include <swelter/assert.hpp>
#include <swelter/detail/meta.hpp>
#include <type_traits>
#include <vector>
#include <array>
#include <algorithm>
#include <memory>
#include <utility>
#include <cstdint>
#include <atomic>

namespace Swelter
{

    /**
     * @brief Type-erased description of a component type.
     *
     * The archetype storage only knows components through this struct, so it can
     * size, move and destroy them without knowing their C++ type.
     */
    struct ComponentInfo
    {
        // Component data
        std::uint32_t size          {0};        ///< Size in bytes. 0 for tags (empty types), which have no column.
        std::uint32_t align         {0};        ///< Alignment in bytes (alignof).
        bool trivially_copyable     {false};    ///< True if it can be moved with memcpy and needs no destructor call.
        bool is_empty               {false};    ///< True if it is a tag (std::is_empty_v).
        // Component type-erase functions
        void (*destroy)(void*) = nullptr;                   ///< Calls the destructor of the object at the given address.
        void (*move_construct)(void*, void*) = nullptr;     ///< Move-constructs into the first address from the object at the second one.
        void (*move_assign)(void*,void*) = nullptr;         ///< Move-assigns the object at the second address into the first one. If T can't be assigned, destroys the first one and move-constructs it again.

        bool valid                  {false};    ///< True once the component is registered: makeCMPInfo() sets it. The free slots of the registry keep false.
    };

    /**
     * @brief Builds the ComponentInfo of type @p T.
     * @tparam T Component type.
     * @return Size, alignment, traits and type-erased functions of @p T.
     */
    template<typename T>
    ComponentInfo makeCMPInfo()
    {
        return ComponentInfo{
            .size  =  std::is_empty_v<T> ?  std::uint32_t{0} : static_cast<std::uint32_t>(sizeof(T)),
            .align = alignof(T),
            .trivially_copyable = std::is_trivially_copyable_v<T>,
            .is_empty = std::is_empty_v<T>,
            .destroy = ([](void* ptr) {
                std::destroy_at(static_cast<T*>(ptr));
            }),
            .move_construct = ([](void* to, void* from) {
                std::construct_at(static_cast<T*>(to), std::move(*static_cast<T*>(from)));
            }),
            .move_assign = ([](void* to, void* from){
                if constexpr(std::is_move_assignable_v<T>)
                {
                    *static_cast<T*>(to) = std::move(*static_cast<T*>(from));
                }
                else
                {
                    std::destroy_at(static_cast<T*>(to));
                    std::construct_at(static_cast<T*>(to), std::move(*static_cast<T*>(from)));
                }
            }),
            .valid = true
        };
    }

    /**
     * @brief Requirements of a type to be used as a component.
     *
     * - An object type that is not an array.
     * - Alignment not greater than COLUMN_ALIGN, so it fits in an aligned column.
     * - Nothrow move and nothrow destruction: rows are moved and destroyed when
     *   entities are removed, and those operations must not fail halfway.
     */
    template<typename T>
    concept Component = (!std::is_array_v<T> &&
                        std::is_object_v<T> &&
                        (alignof(T) <= COLUMN_ALIGN) &&
                        std::is_nothrow_move_constructible_v<T> &&
                        std::is_nothrow_destructible_v<T>
                    );

    
    using CmpId_t = std::uint32_t;  ///< Component ID type.
    
    /**
     * @brief Global registry that gives each component type a runtime ID.
     *
     * Any C++ type that satisfies Component can be used without declaring it first:
     * the first time it is used it gets the next free ID (a counter), so IDs are small and dense.
     * @note IDs depend on the order of first use. They are not constexpr and are not stable between runs.
     * @note Thread-safe: components can be registered from any thread, also while jobs are running
     *       (for example, a command buffer that creates an entity with a new component).
     *       - The same type from two threads: its ID is kept in a function-local static, whose
     *         initialization the compiler synchronizes, so only one thread registers it and the
     *         others wait for it.
     *       - Two different types at the same time: each one takes its slot with an atomic counter,
     *         so they never get the same ID.
     *       - The table has a fixed size (MAX_COMPONENTS) and never reallocates, so reading it
     *         (info()) needs no lock.
     */
    struct CmpRegistry
    {

        /**
         * @brief Returns the ID of @p T, registering it the first time.
         *
         * cv-qualifiers and references are removed, so `T`, `const T` and `T&` share the same ID.
         * @tparam T Component type.
         * @return The ID of @p T.
         */
        template<typename T>
        static CmpId_t id() requires Component<std::remove_cvref_t<T>>
        {
            return typeId<std::remove_cvref_t<T>>();
        }

        /**
         * @brief Registers several component types at once, in the given order.
         *
         * Optional: it only fixes the order of the IDs.
         * @tparam Ts Component types.
         */
        template<typename... Ts>
        static void registerComponents()
        {
            (id<Ts>(), ...);
        }

        /**
         * @brief Returns the information of the component with ID @p id.
         * @param id ID of an already registered component.
         * @return A copy of its ComponentInfo.
         * @pre @p id was returned by id() (checked only in debug).
         */
        static ComponentInfo info(CmpId_t id)
        {
            SWELTER_ASSERT(id < cmpinfo().size(), "Out of bounds id");
            SWELTER_ASSERT(cmpinfo()[id].valid, "ComponentInfo::info called with invalid id.");

            return cmpinfo()[id];
        }

        /**
         * @brief Returns the information of component @p T, registering it the first time.
         * @tparam T Component type.
         * @return A copy of its ComponentInfo.
         */
        template<typename T>
        static ComponentInfo info()
        {
            return info(id<T>());
        }

        /**
         * @brief Number of registered component types.
         * @warning While another thread is registering a type, the count can include its slot
         *          before its information is written. Use it outside parallel work (tests, debug).
         */
        static std::size_t count() noexcept
        {
            return next_id.load();
        }

        private:
            /// Next free slot of the table, which is also the number of registered types.
            /// fetch_add gives each new type its own slot, even if two threads register at the same time.
            inline static constinit std::atomic<std::size_t> next_id{0};

            /**
             * @brief Holds the ID of @p T in a function-local static, so it is assigned only once.
             */
            template<Component T>
            static CmpId_t typeId()
            {
                static const CmpId_t id = enlistType(makeCMPInfo<T>());

                return id;
            }

            /**
             * @brief Takes the next free slot of the registry and writes the component in it.
             * @param cmpinfo0 Information of the new component.
             * @return The ID given to it (its index in the registry).
             * @pre The registry has less than MAX_COMPONENTS types (checked only in debug).
             */
            static CmpId_t enlistType(ComponentInfo cmpinfo0)
            {
                const std::size_t idx = next_id.fetch_add(1);

                SWELTER_ASSERT(idx < MAX_COMPONENTS, "Max component capacity exceeded.");

                cmpinfo()[idx] = cmpinfo0;

                return static_cast<CmpId_t>(idx);
            }

            /**
             * @brief Information of each component, indexed by ID.
             *
             * Function-local static: it is built on first use, so there is no static
             * initialization order problem, and it works the same in every compiler.
             * Fixed size: it never reallocates, so info() can read it while another thread
             * registers a type. Free slots keep ComponentInfo::valid at false.
             */
            static std::array<ComponentInfo,MAX_COMPONENTS>& cmpinfo()
            {
                static std::array<ComponentInfo,MAX_COMPONENTS> v;
                return v;
            }
    };

    using BundleId_t = std::uint32_t;  ///< Bundle ID type.

    /**
     * @brief Global registry that gives each set of component types (a bundle) a runtime ID.
     *
     * A bundle is registered the first time it is used: its component IDs are computed
     * and sorted only once, so creating or changing entities with several components
     * doesn't need to sort them again.
     * @note `<A,B>` and `<B,A>` are different bundles with the same IDs: both lead to the same archetype.
     * @note Thread-safe: bundles can be registered from any thread, also while jobs are running
     *       (for example, a command buffer that creates an entity with a new set of components).
     *       - The same bundle from two threads: its ID is kept in a function-local static, whose
     *         initialization the compiler synchronizes, so only one thread registers it and the
     *         others wait for it.
     *       - Two different bundles at the same time: each one takes its slot with an atomic
     *         counter, so they never get the same ID.
     *       - The table has a fixed size (MAX_BUNDLES) and never reallocates, so reading it
     *         (ids(), declaredIds()) needs no lock and the references it returns never dangle.
     */
    struct BundleRegistry
    {
        /**
         * @brief Returns the ID of the bundle of @p Ts, registering it the first time.
         *
         * cv-qualifiers and references are removed, so `<const A&, B>` and `<A, B>` share the same ID.
         * @tparam Ts Component types.
         * @return The ID of the bundle.
         * @pre No type is repeated (checked at compile time).
         */
        template<typename... Ts>
        static BundleId_t id()
        {
            static_assert(detail::is_unique_v<std::remove_cvref_t<Ts>...>);

            return idImpl<std::remove_cvref_t<Ts>...>();
        }

        /**
         * @brief Component IDs of a bundle.
         * @param id ID of an already registered bundle.
         * @return Its component IDs, sorted.
         * @pre `id` was returned by id() (checked only in debug).
         * @note The reference stays valid for the whole program: the table never reallocates.
         */
        static const std::vector<CmpId_t>& ids(const BundleId_t id)
        {
            SWELTER_ASSERT(id < bundles().size(), "Out of bounds bundle id.");
            SWELTER_ASSERT(bundles()[id].valid, "Bundle id not registered.");

            return bundles()[id].sorted;
        }

        /**
         * @brief Component IDs of a bundle, in the order its types were written.
         *
         * The k-th ID is the one of the k-th type of the bundle. World uses it to know which
         * column each argument of create() or add() goes to.
         * @param id ID of an already registered bundle.
         * @return Its component IDs, unsorted.
         * @pre `id` was returned by id() (checked only in debug).
         * @note The reference stays valid for the whole program: the table never reallocates.
         */
        static const std::vector<CmpId_t>& declaredIds(const BundleId_t id)
        {
            SWELTER_ASSERT(id < bundles().size(), "Out of bounds bundle id.");
            SWELTER_ASSERT(bundles()[id].valid, "Bundle id not registered.");

            return bundles()[id].declared;
        }
        private:
            /// Next free slot of the table, which is also the number of registered bundles.
            /// fetch_add gives each new bundle its own slot, even if two threads register at the same time.
            inline static constinit std::atomic<std::size_t> next_id{0};

            /**
             * @brief Component IDs of a registered bundle.
             */
            struct BundleInfo
            {
                std::vector<CmpId_t> sorted;    ///< Sorted IDs: the set of the bundle.
                std::vector<CmpId_t> declared;  ///< Same IDs in the order of the types.
                bool valid {false};             ///< True once the bundle is registered. The free slots of the table keep false.
            };

            /**
             * @brief Takes the next free slot of the registry and writes the bundle in it.
             * @tparam Ts Component types, without cv-qualifiers or references.
             * @return The ID given to it (its index in the registry).
             * @pre The registry has less than MAX_BUNDLES bundles (checked only in debug).
             */
            template<typename... Ts>
            static BundleId_t enlist()
            {
                std::vector<CmpId_t> declared = { CmpRegistry::id<Ts>()... };
                std::vector<CmpId_t> sorted = declared;

                std::sort(sorted.begin(), sorted.end());

                const std::size_t idx = next_id.fetch_add(1);
                SWELTER_ASSERT(idx < MAX_BUNDLES, "Max number of Bundles reached.");
                bundles()[idx] = BundleInfo{std::move(sorted), std::move(declared), true};

                return static_cast<BundleId_t>(idx);
            }

            /**
             * @brief Holds the ID of the bundle in a function-local static, so it is registered only once.
             *
             * Receives the types already cleaned by id(), so every spelling of the same
             * types shares this one instance.
             */
            template<typename... Ts>
            static BundleId_t idImpl()
            {
                static const BundleId_t id = enlist<Ts...>();

                return id;
            }

            /**
             * @brief Component IDs of each bundle, indexed by ID.
             *
             * Function-local static: it is built on first use, so there is no static
             * initialization order problem, and it works the same in every compiler.
             * Fixed size: it never reallocates, so ids() and declaredIds() can read it while
             * another thread registers a bundle. Free slots keep BundleInfo::valid at false.
             */
            static std::array<BundleInfo, MAX_BUNDLES>& bundles()
            {
                static std::array<BundleInfo, MAX_BUNDLES> v;
                return v;
            }
    };

    /**
     * @brief Requirements of a singleton type: an object type that can be destroyed.
     *
     * Unlike Component, a singleton doesn't need a noexcept move: it is built once in
     * the singleton arena and never moves. References, functions and `void` are rejected.
     * @tparam T Type without cv-qualifiers or references.
     */
    template<typename T>
    concept SingletonType = std::is_object_v<T> && std::destructible<T>;

    using SingletonId_t = std::uint32_t;  ///< Singleton ID type.

    /**
     * @brief Global registry that gives each singleton type a runtime ID.
     *
     * A singleton is the only instance of a type in a World (time, input, game settings...).
     * The first time a type is used it gets the next free ID, so IDs are small and dense and
     * the World can keep its singletons in a table indexed by ID.
     * It is separate from CmpRegistry: singletons don't use MAX_COMPONENTS or the archetype bitsets.
     * @note IDs depend on the order of first use. They are not constexpr and are not stable between runs.
     * @note Unlike the other registries, it is thread-safe: each ID is kept in a function-local
     *       static, whose initialization the compiler synchronizes, and the counter is atomic, so
     *       two different types registered at the same time from two threads never get the same ID.
     */
    struct SingletonRegistry
    {
        /**
         * @brief Returns the ID of @p T, registering it the first time.
         *
         * cv-qualifiers and references are removed, so `T`, `const T` and `T&` share the same ID.
         * @tparam T Singleton type.
         * @return The ID of @p T.
         */
        template<typename T>
             requires SingletonType<std::remove_cvref_t<T>>
        static SingletonId_t id()
        {
            return enlist<std::remove_cvref_t<T>>();
        }

        /**
         * @brief Number of registered singleton types.
         */
        static SingletonId_t count()
        {
            return next_id.load();
        }

    private:
        /**
         * @brief Holds the ID of @p T in a function-local static, so it is assigned only once.
         * @tparam T Singleton type, already without cv-qualifiers or references.
         */
        template<SingletonType T>
        static SingletonId_t enlist()
        {
            static const SingletonId_t id = enlist_impl();

            return id;
        }

        /**
         * @brief Takes the next free ID.
         * @return The new ID.
         * @pre Less than MAX_SINGLETONS types are registered (checked only in debug).
         */
        static SingletonId_t enlist_impl()
        {
            const SingletonId_t v = next_id.fetch_add(1);
            SWELTER_ASSERT(v < MAX_SINGLETONS, "Max singleton capacity exceeded");

            return v;
        }
        inline static constinit std::atomic<SingletonId_t> next_id {0};  ///< Next free ID, which is also the number of registered types.
    };
}

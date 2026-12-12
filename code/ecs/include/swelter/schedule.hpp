#pragma once

/**
 * @file schedule.hpp
 * @brief Systems and their execution: each system has its own query and command buffer.
 */

#include <swelter/world.hpp>
#include <swelter/query.hpp>
#include <swelter/commandbuffer.hpp>
#include <string>
#include <bitset>
#include <utility>
#include <type_traits>
#include <memory>
#include <vector>
#include <cstddef>

namespace Swelter
{
    namespace detail
    {
        /**
         * @brief What the Schedule knows about any system, whatever its type.
         *
         * Systems of different types live in the same list through a pointer to this base.
         * Running one costs a virtual call per system and frame, outside the loop over the
         * entities: inside the node the type of the system is known and its call can be inlined.
         *
         * @note Not copyable: a system is only used through its pointer.
         */
        struct SystemBase
        {
            /**
             * @brief Virtual so that destroying a node through the base runs its destructor
             *        (and the one of its command buffer, which discards the pending commands).
             */
            virtual ~SystemBase() = default;

            /**
             * @brief Calls the system with its query, its command buffer, the world and its singletons.
             * @param w World of the system. Non-const only to give write access to the singletons
             *          declared as `Singleton<T>`: the system itself receives a `const World&`, and
             *          structural changes only go through its buffer.
             */
            virtual void run(World& w) = 0;

            /**
             * @brief Applies the command buffer of the system, if it has pending commands.
             *
             * Separate from run(), so the moment it is applied can change (phase 3)
             * without changing the systems.
             */
            virtual void apply() = 0;

            SystemBase(const SystemBase&) = delete;
            SystemBase& operator=(const SystemBase&) = delete;

            std::string name;                       ///< Name of the system, unique in its Schedule.
            std::bitset<MAX_COMPONENTS> read;       ///< Components its query reads (`const T`).
            std::bitset<MAX_COMPONENTS> write;      ///< Components its query writes (`T`).
            std::bitset<MAX_SINGLETONS> singleton_read;     ///< Singletons the system reads (`Singleton<const T>`), by SingletonRegistry ID.
            std::bitset<MAX_SINGLETONS> singleton_write;    ///< Singletons the system writes (`Singleton<T>`), by SingletonRegistry ID.

        protected:
            /**
             * @brief Only a SystemNode builds the base.
             * @param name0 Name of the system.
             */
            explicit SystemBase(std::string name0) :
                name(std::move(name0))
            {
            }
        };

        /**
         * @brief A registered system: the callable, its query and its command buffer.
         *
         * The callable is stored by value, so a mutable lambda or a struct with members
         * keeps its state between frames.
         *
         * @tparam F Type of the callable, as Schedule::add() deduces it: `Lambda&` for an lvalue
         *           (the node keeps a copy) or `Lambda` for an rvalue (it is moved).
         * @tparam Terms Terms of the system, as written in Schedule::add: query terms and `Swelter::Singleton<T>`.
         */
        template<typename F, typename... Terms>
        struct SystemNode final : public SystemBase
        {
            // Filter drops the types that match the predicate, so each list keeps the opposite of its predicate.
            using SingletonTerms = detail::Filter_t<detail::IsNotSingletonTerm, Terms...>;  ///< Only the Singleton terms, e.g. `detail::Typelist<Swelter::Singleton<const Time>>`.
            using CmpTerms       = detail::Filter_t<detail::IsSingletonTerm, Terms...>;     ///< The query terms, without the singletons.
            using QueryType      = detail::replace_t<Query, CmpTerms>;                  ///< Query built from the query terms, e.g. `Query<CPhysics, const CInput>`.

            /**
             * @brief Builds the query and the buffer on @p w and copies the access modes into the base.
             *
             * Building the query matches it against the archetypes that already exist: O(archetypes).
             * @param w World of the system.
             * @param name0 Name of the system.
             * @param f0 The callable, forwarded as @p F says.
             */
            explicit SystemNode(World& w, std::string name0, F&& f0) :
                SystemBase(std::move(name0)),
                f(std::forward<F>(f0)),
                query(w),
                cmd(w)
            {
                SystemBase::read = query.getReads();
                SystemBase::write = query.getWrites();
                // A member function and not a lambda inside the fold: Clang 18 crashes with a lambda
                // inside a pack expansion inside another lambda.
                [this]<typename... Ts>(detail::Typelist<Ts...>) {
                    (setSingletonAccess<Ts>(), ...);
                }(SingletonTerms{});
            }

            /**
             * @copydoc SystemBase::run
             */
            void run(World& w) override
            {
                [&]<typename... Ts>(detail::Typelist<Ts...>) {
                    f(query, cmd, std::as_const(w), w.getSingleton<detail::SingletonInner_t<Ts>>()...);
                }(SingletonTerms{});
            }

            /**
             * @copydoc SystemBase::apply
             */
            void apply() override
            {
                if (!cmd.empty())
                {
                    cmd.apply();
                }
            }

        private:
            /**
             * @brief Marks the singleton of the term @p T as read (`Singleton<const T>`) or written (`Singleton<T>`).
             * @tparam T A `Swelter::Singleton<>` term.
             */
            template<typename T>
            void setSingletonAccess()
            {
                using S = detail::SingletonInner_t<T>;
                if constexpr (std::is_const_v<S>)
                {
                    SystemBase::singleton_read.set(SingletonRegistry::id<S>());
                }
                else
                {
                    SystemBase::singleton_write.set(SingletonRegistry::id<S>());
                }
            }

            std::decay_t<F> f;          ///< The system, by value.
            QueryType query;            ///< Its query, cached between frames.
            CommandBuffer cmd;          ///< Its command buffer, reused between frames.
        };
    } // namespace detail

    /**
     * @brief Owns the systems of a world and runs them in registration order.
     *
     * A system is any callable with the signature
     * `void(Query<Terms...>&, CommandBuffer&, const World&, Singletons&...)`, registered with its
     * terms: the query terms and one `Swelter::Singleton<T>` per singleton it uses. The singletons
     * arrive after the three fixed parameters, in the order they are declared.
     *
     * @code
     * Swelter::World w;
     * w.emplaceSingleton<Time>();
     * Swelter::Schedule schedule(w);
     *
     * schedule.add<Swelter::Singleton<Time>>("time",
     *     [](auto&, Swelter::CommandBuffer&, const Swelter::World&, Time& time) {
     *         time.dt = frameTime();
     *     });
     *
     * schedule.add<const Velocity, Position, Swelter::Singleton<const Time>>("movement",
     *     [](auto& q, Swelter::CommandBuffer&, const Swelter::World&, const Time& time) {
     *         q.each([&](const Velocity& v, Position& p) { p.x += v.x * time.dt; });
     *     });
     *
     * while (running)
     * {
     *     schedule.run();
     * }
     * @endcode
     *
     * Each system has its own query (cached between frames) and its own CommandBuffer, applied
     * when the system ends. The world stays as storage only; in phase 3 this class becomes the
     * scheduler, which will use the access modes of each system.
     *
     * @note Can be moved but not copied.
     * @warning Must be destroyed before the World it runs on: the systems keep pointers to it.
     * @warning Not thread-safe.
     */
    class Schedule
    {
    public:
        /**
         * @brief Creates an empty schedule for @p w.
         * @param w World the systems will run on.
         */
        explicit Schedule(World& w) :
            world(&w),
            systems()
        {
        }

        /**
         * @brief Registers a system, which runs after the ones registered before.
         *
         * Builds its query, which is matched against the existing archetypes (O(archetypes),
         * only once), and its command buffer, which takes no memory until it records a value.
         *
         * @code
         * schedule.add<const Health, Swelter::With<TEnemy>>("death",
         *     [](auto& q, Swelter::CommandBuffer& cmd, const Swelter::World&) {
         *         q.each([&](Swelter::Entity e, const Health& h) { if (h.h <= 0.f) cmd.destroy(e); });
         *     });
         * @endcode
         *
         * A system that uses singletons declares them as terms and receives them as parameters:
         * @code
         * schedule.add<Position, Swelter::Singleton<const Time>, Swelter::Singleton<Score>>("collect",
         *     [](auto& q, Swelter::CommandBuffer&, const Swelter::World&, const Time& time, Score& score) { ... });
         * @endcode
         *
         * @tparam Terms Terms of the system: query terms (data terms, `Swelter::With<T>`, `Swelter::Without<T>`)
         *               and `Swelter::Singleton<T>` (write) or `Swelter::Singleton<const T>` (read).
         * @tparam F Type of the callable, deduced. An lvalue is copied and an rvalue is moved.
         * @param name Name of the system, to debug and to measure it.
         * @param f The system: `void(Query<query terms...>&, CommandBuffer&, const World&, Singletons&...)`,
         *          with one reference per singleton in the order they are declared (`const T&` for
         *          `Singleton<const T>`, `T&` for `Singleton<T>`). A parameter it doesn't use can be
         *          left unnamed. With `auto&` for the query, the terms are not repeated.
         * @pre @p f can be called with that signature (checked at compile time).
         * @pre Each singleton is declared only once (checked at compile time).
         * @pre Every declared singleton exists in the world when the system runs (checked only in debug).
         * @pre No other system of this schedule has the same name (checked only in debug).
         * @pre The schedule is not running: a system can't add systems (checked only in debug).
         * @warning A lambda that captures by reference must not outlive what it captures.
         * @warning A singleton received by value (`Time time` instead of `Time& time`) compiles,
         *          but the system works on a copy and its writes are lost.
         * @warning A system must not capture the World to change it directly: structural
         *          changes only go through its CommandBuffer. Outside an iteration this is not
         *          detected, but it breaks the guarantees the phase 3 scheduler relies on.
         */
        template<typename... Terms, typename F>
        void add(std::string name, F&& f)
        {
            using Node = detail::SystemNode<F, Terms...>;

            [&]<typename... Ts>(detail::Typelist<Ts...>) {
                static_assert(std::is_invocable_v<std::decay_t<F>&, typename Node::QueryType&, CommandBuffer&, const World&, detail::SingletonInner_t<Ts>& ...>, "Schedule::add: the system must be callable as (Query<query terms...>&, CommandBuffer&, const World&, one reference per Singleton<T> in the order they are declared: const T& for Singleton<const T>, T& for Singleton<T>).");
                static_assert(detail::is_unique_v<std::remove_cv_t<detail::SingletonInner_t<Ts>>...>, "Schedule::add: each singleton can be declared only once (Singleton<T> and Singleton<const T> are the same singleton).");
            }(typename Node::SingletonTerms{});

            #if SWELTER_DEBUG
                SWELTER_ASSERT(!running, "Schedule::add: adding a system while the schedule is running is not allowed.");
                for (const auto& sys : systems)
                {
                    SWELTER_ASSERT(sys->name != name, "Schedule::add: a system with this name already exists.");
                }
            #endif

            systems.push_back(std::make_unique<Node>(*world, std::move(name), std::forward<F>(f)));
        }

        /**
         * @brief Runs one frame: every system in registration order.
         *
         * Each system runs and then its command buffer is applied. So a system sees the
         * structural changes of the systems before it, but not its own until the next frame.
         * Changes to component values are seen at once.
         *
         * @pre Not called while iterating a query of the world (checked only in debug, by apply()).
         * @pre Not called from inside one of its systems (checked only in debug).
         */
        void run()
        {
            #if SWELTER_DEBUG
                SWELTER_ASSERT(!running, "Schedule::run: a schedule cannot be run recursively.");
                running = true;
            #endif

            for (const auto& sys : systems)
            {
                sys->run(*world);
                sys->apply();
            }

            #if SWELTER_DEBUG
                running = false;
            #endif
        }

        /**
         * @brief Takes the systems of @p other. The systems don't move, only their pointers.
         */
        Schedule(Schedule&&) = default;

        /**
         * @brief Destroys the systems of this schedule and takes the ones of @p other.
         */
        Schedule& operator=(Schedule&&) = default;

        Schedule(const Schedule&) = delete;
        Schedule& operator=(const Schedule&) = delete;

        #if SWELTER_DEBUG
            /**
             * @brief Test only: number of registered systems.
             *
             * Only available in debug builds.
             */
            std::size_t debugSystemCount() const noexcept
            {
                return systems.size();
            }

            /**
             * @brief Test only: the system registered in position @p i (registration order).
             *
             * Only available in debug builds.
             * @param i Index of the system.
             * @return The system, to read its name and its access modes.
             * @pre `i < debugSystemCount()` (checked).
             */
            const detail::SystemBase& debugSystem(const std::size_t i) const noexcept
            {
                SWELTER_ASSERT(i < systems.size());
                return *systems[i];
            }
        #endif

    private:
        World* world;                                               ///< World the systems run on.
        std::vector<std::unique_ptr<detail::SystemBase>> systems;   ///< Systems in registration order.
        #if SWELTER_DEBUG
            bool running{ false };                                  ///< True while run() is running. Not atomic: a schedule runs on one thread.
        #endif
    };
} // namespace Swelter

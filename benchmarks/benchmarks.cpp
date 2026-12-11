#include "benchmarks.hpp"

#include "bench_main.hpp"

#include <optional>
#include <vector>

/*
    Same tests as the dummy ECS and enttbenchmarks.cpp, with the same names, implemented with Swelter.
    Registering a system is building it, which creates its query (see benchmarks.hpp).

    The chunk pool and the component registry are global: when the world is rebuilt, its chunks go back
    to the pool and the next world reuses them, so from the second iteration on no memory is allocated
    for chunks. EnTT frees and allocates again its memory with every registry.
*/

/*
    Create N empty entities in an empty world.
    The world is rebuilt every iteration (paused); its construction is not measured.
*/
static void BM_CREATEENTITES(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            benchmark::DoNotOptimize(w->create());
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATEENTITES)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Add 1 component (CPhysics) to N empty entities.
    Adding changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_CREATE1CMP(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    std::vector<Entity> keys;
    keys.resize(n);
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create();
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->add(keys[i], CPhysics{});
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATE1CMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Add 3 components (CPhysics, CRender, CTransform) to N empty entities in one add (one bundle, one move).
    Adding changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_CREATE3CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    std::vector<Entity> keys;
    keys.resize(n);
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create();
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->add(keys[i], CPhysics{}, CRender{}, CTransform{});
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATE3CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Add 5 components (CPhysics, CRender, CTransform, CGeneric<0>, CGeneric<1>) to N empty entities in one add.
    Adding changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_CREATE5CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    std::vector<Entity> keys;
    keys.resize(n);
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create();
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->add(keys[i], CPhysics{}, CRender{}, CTransform{}, CGeneric<0>{}, CGeneric<1>{});
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATE5CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Destroy N entities with 1 component (CPhysics). No systems registered.
    Destroying changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_ERASEENTITYW1CMP(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{});
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->destroy(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ERASEENTITYW1CMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Destroy N entities with 3 components (CPhysics, CRender, CTransform). No systems registered.
    Destroying changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_ERASEENTITYW3CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{}, CRender{}, CTransform{});
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->destroy(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ERASEENTITYW3CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Destroy N entities with 5 components (CPhysics, CRender, CTransform, CGeneric<0>, CGeneric<1>).
    No systems registered. Destroying changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_ERASEENTITYW5CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{}, CRender{}, CTransform{}, CGeneric<0>{}, CGeneric<1>{});
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->destroy(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ERASEENTITYW5CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Remove 1 component (CPhysics) from N entities. No systems registered.
    Removing changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_ERASECMP(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{});
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->remove<CPhysics>(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ERASECMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Remove 2 components (CPhysics, CTransform) from N entities in one remove. No systems registered.
    Removing changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_ERASECMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{}, CTransform{});
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->remove<CPhysics, CTransform>(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ERASECMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Destroy N empty entities. No systems registered.
    Destroying changes the world, so it is rebuilt every iteration (paused).
*/
static void BM_DESTROYENTITIES(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create();
        }
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->destroy(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_DESTROYENTITIES)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Access 1 component (CPhysics) of N entities with get, in creation order, and write it.
    Accessing does not change the structure of the world, so it is built only once.
*/
static void BM_GETCMP(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        keys[i] = w.create(CPhysics{});
    }

    // Perform benchmark
    for (auto _ : state)
    {
        for(int64_t i{}; i < n; ++i)
        {
            w.get<CPhysics>(keys[i]).vx = 33.f;
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_GETCMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Update RenderSystem (1 component: CRender) over N entities that all match its query.
    Updating does not change the structure of the world, so it is built only once.
*/
static void BM_ITERATESINGLECMP(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        w.create(CRender{});
    }
    RenderSystem rendersys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        rendersys.update();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ITERATESINGLECMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Update PhysicsSystem (2 components: CPhysics, CTransform) over N entities that all match its query.
    Updating does not change the structure of the world, so it is built only once.
*/
static void BM_ITERATETWOCMPS(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        w.create(CPhysics{}, CTransform{});
    }
    PhysicsSystem physys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.update();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ITERATETWOCMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Update PhysicsSystem over N entities where only half (the odd ones) match its query:
    all have CPhysics, only half have CTransform. In the dummy and in EnTT the matching entities are
    interleaved with the rest; in Swelter they are in their own archetype, so iteration stays contiguous.
    Updating does not change the structure of the world, so it is built only once.
*/
static void BM_ITERATETWOCMPSHALF(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        if(i % 2)
        {
            w.create(CPhysics{}, CTransform{});
        }
        else
        {
            w.create(CPhysics{});
        }
    }
    PhysicsSystem physys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.update();
    }
    // Only half of the entities match the query
    state.SetItemsProcessed(state.iterations() * (state.range(0) / 2));
}
BENCHMARK(BM_ITERATETWOCMPSHALF)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Add and remove a component to N entities. Adding and then removing leaves the world as it was,
    so it can be built only once. Each entity counts as 2 operations (add + remove).

    In the dummy, a cached system stored entities, so ADDREMOVECMPCACHED had to insert into and erase from
    its cache. A Swelter query stores archetypes and structural changes never touch it, so both tests
    should cost the same: the difference with the dummy is the point of the test.
    The first iteration creates the archetype with CHealth and the edges of the graph; the rest reuse them.
*/

// CHealth is not in the query of any registered system
static void BM_ADDREMOVECMP(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        keys[i] = w.create(CPhysics{}, CTransform{});
    }
    PhysicsSystem physys{w};
    RenderSystem  rendersys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        for(int64_t i{}; i < n; ++i)
        {
            w.add(keys[i], CHealth{});
        }
        for(int64_t i{}; i < n; ++i)
        {
            w.remove<CHealth>(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0) * 2);
}
BENCHMARK(BM_ADDREMOVECMP)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

// CHealth completes the query of HealthSystem: in the dummy every add and remove updated its cache
static void BM_ADDREMOVECMPCACHED(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        keys[i] = w.create(CPhysics{}, CTransform{});
    }
    PhysicsSystem physys{w};
    RenderSystem  rendersys{w};
    HealthSystem  healthsys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        for(int64_t i{}; i < n; ++i)
        {
            w.add(keys[i], CHealth{});
        }
        for(int64_t i{}; i < n; ++i)
        {
            w.remove<CHealth>(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0) * 2);
}
// With 1M again: the dummy could not run it (O(n^2)), Swelter must be linear
BENCHMARK(BM_ADDREMOVECMPCACHED)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Register a system with N entities already created: in Swelter, build its query.
    The query looks at archetypes, not entities, so its cost is O(archetypes) and does not depend on N.

    Unlike the dummy and EnTT, the world is built only once: building a query does not change the
    structure of the world, so every iteration finds the same world. Rebuilding it (paused) is not an
    option: the query takes ~1 us, so Google Benchmark needs ~10^5 iterations to reach its minimum
    time, each one with a paused 1M-entity world to build (hours per repetition).
    Each iteration builds and destroys the system; destroying it only frees the vector of its query.
*/
static void BM_REGISTERSYSTEM(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        w.create(CPhysics{}, CTransform{});
    }

    // Perform benchmark
    for (auto _ : state)
    {
        PhysicsSystem physys{w};
        benchmark::DoNotOptimize(physys);
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_REGISTERSYSTEM)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Destroy N entities that match the queries of the registered systems (PhysicsSystem and HealthSystem).
    In the dummy, every destroy erased the entity from 2 caches; in Swelter the queries are not touched.
    Destroying changes the world, so it is rebuilt every iteration (paused), and its systems with it.
*/
static void BM_DESTROYENTITIESCACHED(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::vector<Entity> keys;
    keys.resize(n);
    std::optional<World> w;
    std::optional<PhysicsSystem> physys;
    std::optional<RenderSystem>  rendersys;
    std::optional<HealthSystem>  healthsys;
    for (auto _ : state)
    {
        // Set World. The systems go first: their queries point to the old world
        state.PauseTiming();
        physys.reset();
        rendersys.reset();
        healthsys.reset();
        w.emplace();
        for(int64_t i{}; i < n; ++i)
        {
            keys[i] = w->create(CPhysics{}, CTransform{}, CHealth{});
        }
        physys.emplace(*w);
        rendersys.emplace(*w);
        healthsys.emplace(*w);
        state.ResumeTiming();

        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            w->destroy(keys[i]);
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
// With 1M again: the dummy could not run it (O(n^2)), Swelter must be linear
BENCHMARK(BM_DESTROYENTITIESCACHED)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Game scenario: one frame updating several systems over a world with heterogeneous entities.
        - 50% units:       CTransform, CPhysics, CRender, CHealth (half TPlayer, half TEnemy)
        - 30% props:       CTransform, CRender
        - 20% projectiles: CTransform, CPhysics (TBullet)
    Each entity is created directly in its final archetype; building the world is not measured.
*/
static void buildGameScenario(World& w, const int64_t n)
{
    for(int64_t i{}; i < n; ++i)
    {
        const int64_t type = i % 10;
        if(type < 5)
        {
            if(i % 2)
            {
                w.create(CTransform{}, CPhysics{}, CRender{}, CHealth{}, TPlayer{});
            }
            else
            {
                w.create(CTransform{}, CPhysics{}, CRender{}, CHealth{}, TEnemy{});
            }
        }
        else if(type < 8)
        {
            w.create(CTransform{}, CRender{});
        }
        else
        {
            w.create(CTransform{}, CPhysics{}, TBullet{});
        }
    }
}

static void BM_GAMESCENARIO(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    buildGameScenario(w, n);

    PhysicsSystem physys{w};
    RenderSystem  rendersys{w};
    HealthSystem  healthsys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.update();
        healthsys.update();
        rendersys.update();
    }
    // Entities in the world updated per second (one frame per iteration)
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_GAMESCENARIO)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Extra tests, not in the dummy.
*/

/*
    Create N entities with 3 components (CPhysics, CRender, CTransform) in one create: each entity goes
    straight to its final archetype, with no empty archetype in between. It is how the ECS is meant to be
    used; compare it with CREATEENTITES + CREATE3CMPS. Same test in enttbenchmarks.cpp.
    The world is rebuilt every iteration (paused); its construction is not measured.
*/
static void BM_CREATEWITH3CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            benchmark::DoNotOptimize(w->create(CPhysics{}, CRender{}, CTransform{}));
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATEWITH3CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    Same as BM_CREATEWITH3CMPS with 5 components (CPhysics, CRender, CTransform, CGeneric<0>, CGeneric<1>).
    Compare it with CREATEENTITES + CREATE5CMPS.
*/
static void BM_CREATEWITH5CMPS(benchmark::State& state)
{
    const int64_t  n = state.range(0);
    std::optional<World> w;
    for (auto _ : state)
    {
        // Set World
        state.PauseTiming();
        w.emplace();
        state.ResumeTiming();
        // Perform benchmark
        for(int64_t i{}; i < n; ++i)
        {
            benchmark::DoNotOptimize(w->create(CPhysics{}, CRender{}, CTransform{}, CGeneric<0>{}, CGeneric<1>{}));
        }
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_CREATEWITH5CMPS)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    The iteration tests with eachChunk instead of each: a loop over the spans of each chunk, written by hand.
    Same world and same work (step()) as their originals, so the difference is the cost of each.
    Updating does not change the structure of the world, so it is built only once.
*/
static void BM_ITERATESINGLECMP_CHUNK(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        w.create(CRender{});
    }
    RenderSystem rendersys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        rendersys.updateChunk();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ITERATESINGLECMP_CHUNK)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

static void BM_ITERATETWOCMPS_CHUNK(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        w.create(CPhysics{}, CTransform{});
    }
    PhysicsSystem physys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.updateChunk();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_ITERATETWOCMPS_CHUNK)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

static void BM_ITERATETWOCMPSHALF_CHUNK(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    for(int64_t i{}; i < n; ++i)
    {
        if(i % 2)
        {
            w.create(CPhysics{}, CTransform{});
        }
        else
        {
            w.create(CPhysics{});
        }
    }
    PhysicsSystem physys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.updateChunk();
    }
    // Only half of the entities match the query
    state.SetItemsProcessed(state.iterations() * (state.range(0) / 2));
}
BENCHMARK(BM_ITERATETWOCMPSHALF_CHUNK)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

static void BM_GAMESCENARIO_CHUNK(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    buildGameScenario(w, n);

    PhysicsSystem physys{w};
    RenderSystem  rendersys{w};
    HealthSystem  healthsys{w};

    // Perform benchmark
    for (auto _ : state)
    {
        physys.updateChunk();
        healthsys.updateChunk();
        rendersys.updateChunk();
    }
    // Entities in the world updated per second (one frame per iteration)
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_GAMESCENARIO_CHUNK)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

/*
    The same frame as BM_GAMESCENARIO, run by a Schedule: the queries live in the schedule, and every
    system is called through a virtual call and has its command buffer applied (empty here).
    The difference with BM_GAMESCENARIO is the cost of the Schedule, which is per system, not per entity.
    The terms must be the same as the queries of the system structs, and the order the same as BM_GAMESCENARIO.
*/
static void BM_GAMESCENARIO_SCHEDULE(benchmark::State& state)
{
    // Set World
    const int64_t  n = state.range(0);
    World w;
    buildGameScenario(w, n);

    Swelter::Schedule sched{w};
    sched.add<const CPhysics, CTransform>("physics", [](auto& q, Swelter::CommandBuffer&, const World&){
        q.each([](const CPhysics& phy, CTransform& tra){
            PhysicsSystem::step(phy, tra);
        });
    });
    sched.add<CHealth, const CTransform>("health", [](auto& q, Swelter::CommandBuffer&, const World&){
        q.each([](CHealth& hea, const CTransform& tra){
            HealthSystem::step(hea, tra);
        });
    });
    sched.add<CRender>("render", [](auto& q, Swelter::CommandBuffer&, const World&){
        q.each([](CRender& ren){
            RenderSystem::step(ren);
        });
    });

    // Perform benchmark
    for (auto _ : state)
    {
        sched.run();
    }
    // Entities in the world updated per second (one frame per iteration)
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_GAMESCENARIO_SCHEDULE)->Arg(1000)->Arg(10000)->Arg(100000)->Arg(1000000);

BENCHMARK_MAIN_WITH_COMPILER()

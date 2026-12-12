# Swelter ECS

[![CI](https://github.com/heatstroke-engine/Swelter-ECS/actions/workflows/ci.yml/badge.svg)](https://github.com/heatstroke-engine/Swelter-ECS/actions/workflows/ci.yml)

An archetype-based, header-only Entity Component System written in C++23 for **HeatStroke Engine**, the 2D engine I am building from scratch for my game *Cry War*.

> **Version 0.1.1.** Single-threaded ECS: world, queries, command buffers, systems and singletons. The job system and the parallel scheduler are the next step (see [Roadmap](#roadmap)). While the major version is 0, a new minor version may break the API. Changes are listed in the [CHANGELOG](CHANGELOG.md).

## Example

```cpp
#include <swelter.hpp>
#include <cstdio>

struct Position { float x{}, y{}; };
struct Velocity { float x{}, y{}; };
struct Health   { float hp{}; };
struct Enemy    {};                 // empty type: a tag
struct Time     { float dt{}; };    // used as a singleton

int main()
{
    Swelter::World world;
    world.emplaceSingleton<Time>(Time{ 1.f / 60.f });

    // Each entity is created directly in its final archetype.
    for (int i = 0; i < 1000; ++i)
    {
        world.create(Position{}, Velocity{ 1.f, 0.5f }, Health{ 100.f });
    }
    Swelter::Entity boss = world.create(Position{}, Health{ 0.f }, Enemy{});

    Swelter::Schedule schedule(world);

    // Reads Velocity and Time, writes Position.
    schedule.add<Position, const Velocity, Swelter::Singleton<const Time>>("movement",
        [](auto& q, Swelter::CommandBuffer&, const Swelter::World&, const Time& time) {
            q.each([&](Position& p, const Velocity& v) {
                p.x += v.x * time.dt;
                p.y += v.y * time.dt;
            });
        });

    // Structural changes go through the system's command buffer.
    schedule.add<const Health, Swelter::With<Enemy>>("death",
        [](auto& q, Swelter::CommandBuffer& cmd, const Swelter::World&) {
            q.each([&](Swelter::Entity e, const Health& h) {
                if (h.hp <= 0.f) cmd.destroy(e);
            });
        });

    for (int frame = 0; frame < 60; ++frame)
    {
        schedule.run();
    }

    float sum = 0.f;
    world.query<const Position>().each([&](const Position& p) { sum += p.x; });
    std::printf("sum of x = %g, boss alive = %d\n", sum, world.isLive(boss));
}
```

## Features

- **Open component types.** Any C++ type with a `noexcept` move can be a component, without registering it first. Empty types are tags.
- **Archetype storage.** Entities with the same set of components live together in fixed-size 16 KB chunks, one 64-byte aligned column per component (SoA).
- **Bundles.** `create` and `add` with several components move the entity only once, following cached edges of the archetype graph.
- **Cached queries.** `world.query<T, const U, With<V>, Without<W>>()` caches archetypes, not entities, so structural changes never touch it. Iterate per entity with `each` or per chunk with `eachChunk`.
- **Command buffers.** Structural changes recorded while iterating and applied later, in a deterministic order.
- **Systems.** A `Schedule` runs systems in registration order. Each system declares the components it reads (`const T`) and writes (`T`), ready for the parallel scheduler.
- **Singletons.** One object per type and world, declared by a system with `Singleton<const T>` or `Singleton<T>` and received as a parameter.
- **Generational entities.** 64-bit handles that detect stale entities, and a paged entity table without hashing.
- **No exceptions.** Errors are caught with assertions in debug builds. Swelter also compiles with `-fno-exceptions`.

## Using it

Requirements: CMake ≥ 3.21 and a C++23 compiler. Tested with GCC 14.2 and Clang 18.1 on Linux, and with GCC 16.2 (MinGW-w64), MSVC 19.52 and Clang 22.1 (clang-cl) on Windows.

Swelter is header-only: link the `Swelter::Swelter` target and include `<swelter.hpp>`.

**FetchContent**

```cmake
include(FetchContent)
FetchContent_Declare(Swelter
    GIT_REPOSITORY https://github.com/heatstroke-engine/Swelter-ECS.git
    GIT_TAG        v0.1.1)
FetchContent_MakeAvailable(Swelter)

target_link_libraries(my_game PRIVATE Swelter::Swelter)
```

**add_subdirectory**

```cmake
add_subdirectory(external/Swelter-ECS)
target_link_libraries(my_game PRIVATE Swelter::Swelter)
```

**Installed package**

```sh
cmake -S Swelter-ECS -B build
cmake --install build --prefix <install dir>
```

```cmake
find_package(Swelter 0.1 REQUIRED)
target_link_libraries(my_game PRIVATE Swelter::Swelter)
```

When Swelter is not the top-level project, its tests and sandbox are not built.

### Configuration

| Macro | Default | Effect |
|---|---|---|
| `SWELTER_DEBUG` | `1` if `NDEBUG` is not defined | Enables the internal assertions and warnings |
| `SWELTER_CHUNK_KB` | `16` | Chunk size in KB (a power of 2) |

Define them before including Swelter or from the build (`target_compile_definitions`).

When an assertion fails, Swelter calls the assert handler and then `std::abort`. The default handlers print to `stderr`; they can be replaced with `Swelter::setAssertHandler` and `Swelter::setWarningHandler`, for example to send them to the engine log. The version is in `<swelter/version.hpp>` (`SWELTER_VERSION_STRING`).

## Performance

Measured with Google Benchmark against [EnTT](https://github.com/skypjack/entt) v4.0.0, with the same tests and components (EnTT systems use owning groups). GCC 16.2, `-O3`, 1M entities, pinned to a P-core of an i7-14700KF, median of 10 repetitions.

| Test | Swelter | EnTT | Swelter / EnTT |
|---|---:|---:|---:|
| Game scenario (3 systems, 1 frame) | 0.28 ms | 0.70 ms | **×0.41** |
| Iterate two components | 0.30 ms | 0.45 ms | **×0.67** |
| Register a system | 30 ns | 9.05 ms | — |
| Create with 5 components (bundle) | 7.96 ms | 39.04 ms | **×0.20** |
| Create, then add 5 components | 10.37 ms | 33.38 ms | **×0.31** |
| Destroy entities with systems registered | 8.53 ms | 59.23 ms | **×0.14** |
| Get a component | 1.84 ms | 1.83 ms | ×1.01 |
| Create, then add 1 component | 9.28 ms | 5.62 ms | ×1.65 |
| Remove a component | 10.90 ms | 4.05 ms | ×2.70 |
| Add and remove a component | 37.56 ms | 11.03 ms | ×3.40 |

Swelter is faster in 14 of 21 tests with GCC, 16 with MSVC and 15 with Clang, and the same wins and losses repeat with the three compilers. It is much faster iterating and creating entities with several components. It is slower adding or removing a single component: that moves the whole row to another archetype, which is the known cost of archetypes. Bundles and command buffers reduce it.

The benchmarks are in [`benchmarks/`](benchmarks/) and the results in [`benchmarks/results/`](benchmarks/results/). The methodology is described in D-01 of [`log/design/decisions.md`](log/design/decisions.md) (in Spanish).

## Why

*Cry War* is a 2D RTS: thousands of units and projectiles that share a handful of component combinations and are updated every frame. That workload rewards contiguous, cache-friendly data and parallel iteration.

Instead of starting with the final design, I am building the ECS in steps and **measuring every step** against EnTT, so each design decision is backed by data.

### From the first ECS to archetypes

The first version (branch `sw/ecs/basic/1.0`) used one **slotmap per component**, generational handles and per-system caches of matching entities. It was faster than EnTT in 7 of 19 tests, but it lost badly where it mattered:

| Problem | Measurement | Cause |
|---|---|---|
| Iteration | ~8–13× slower than EnTT (game scenario, 1M entities: 7.3 ms vs 0.71 ms) | Reading several components jumps between slotmaps: entity → key → slotmap → data |
| Structural changes with cached systems | 474× and 365× slower (add/remove component, destroy entity, 100K entities) | Removing an entity from a cache is a linear `erase`, so the cost is quadratic |

Both problems come from the storage model, so the second version is a redesign around archetypes. The same game scenario now takes 0.28 ms, ×0.04 of the first version.

## Architecture

```
Archetype {Position, Health}
 ├─ Chunk 0  (16 KB, 64-byte aligned)
 │   ┌─────────────┬───┬───────────────┬───┬─────────────┐
 │   │ Entity[816] │pad│ Position[816] │pad│ Health[816] │
 │   └─────────────┴───┴───────────────┴───┴─────────────┘
 │    offset 0          offset 6528         offset 13056
 ├─ Chunk 1  (full)
 └─ Chunk 2  (last one, partially filled)
```

- **Component registry.** A component gets a runtime ID on first use and a type-erased `ComponentInfo` (size, alignment, move and destroy functions), so the storage can handle types it does not know at compile time.
- **Chunks and chunk pool.** All chunks have the same size and a global pool recycles them, so growing an archetype never reallocates or copies existing data. Removing a row moves the last row into the hole, so every chunk except the last one is always full.
- **Archetype graph.** Each archetype caches the transitions to the archetypes with one component (or one bundle) more or less, so a structural change after the first one is a lookup.
- **Queries.** A query keeps the matching archetypes and, for each one, the column of each term. New archetypes are matched incrementally the next time it runs. `each` passes the columns as `restrict` pointers, so simple loops are vectorized.
- **Command buffers.** Commands store their component values in a byte buffer. Entities created through a command buffer get their ID at once and are placed when it is applied.
- **Entity table.** A paged table maps each entity to `{archetype, chunk, row}` without hashing or divisions, and freed indices are reused through a free list stored inside the free records.

## Key design decisions

Each decision was made after comparing alternatives (mostly Unity DOTS, flecs, Bevy and EnTT). All of them, with the data behind them, are in [`log/design/decisions.md`](log/design/decisions.md) (in Spanish).

- **Archetypes over sparse sets:** contiguous iteration that splits naturally into blocks for worker threads, at the cost of more expensive structural changes.
- **Fixed-size chunks over growing columns:** no reallocation spikes, stable memory, and the chunk is the natural unit of work for the job system.
- **64-byte column alignment:** no false sharing between columns and aligned SIMD access, with at most 64 bytes of padding per column.
- **Tags are part of the archetype:** filtering is free, but toggling a tag is a structural change.
- **Queries cache archetypes, not entities:** structural changes never touch them, which removes the quadratic cost of the first version.
- **Explicit command buffers** with a deterministic order, needed for a lockstep RTS.
- **Systems declare their access:** read and write sets of components and singletons, so the parallel scheduler can run systems that don't conflict at the same time.

## Roadmap

| Step | State |
|---|---|
| First ECS with slotmaps + benchmarks vs EnTT | Done |
| Archetype storage: registry, chunks, SoA archetypes, entity table | Done |
| World and archetype graph (cached transitions, bundles) | Done |
| Cached queries, command buffers and systems | Done |
| Singletons | Done |
| Benchmarks: archetype ECS vs first ECS vs EnTT | Done |
| **v0.1.0** (v0.1.1: Clang 18 fix and CI) | Released |
| Job system: parallel iteration over chunks | Next |
| Parallel system scheduler | Planned |

## Building the project

The repository includes tests, a sandbox and the benchmarks. It uses CMake presets with Ninja:

```sh
cmake --preset debug
cmake --build --preset debug
./build/debug/hsecs_tests
```

| Preset | Use |
|---|---|
| `debug`, `release` | Tests and sandbox |
| `bench` | Benchmarks with GCC (Swelter and EnTT, fetched automatically) |
| `bench-msvc`, `bench-clang` | The same benchmarks with MSVC and clang-cl |

| CMake option | Default |
|---|---|
| `SWELTER_BUILD_TESTS`, `SWELTER_BUILD_SANDBOX`, `SWELTER_INSTALL` | `ON` when Swelter is the top-level project |
| `SWELTER_BUILD_BENCHMARKS`, `SWELTER_BUILD_ENTT_BENCHMARKS` | `OFF` (`ON` in the `bench*` presets) |

The scripts in [`scripts/`](scripts/) build and run the tests and benchmarks and turn the results into LaTeX reports.

## Where to look

| File | What is interesting there |
|---|---|
| [`world.hpp`](code/ecs/include/swelter/world.hpp) | Entity operations, bundles and the archetype graph |
| [`query.hpp`](code/ecs/include/swelter/query.hpp) | Incremental archetype matching and the vectorizable `each` |
| [`archetype.hpp`](code/ecs/include/swelter/archetype.hpp) | SoA layout computation and row removal |
| [`commandbuffer.hpp`](code/ecs/include/swelter/commandbuffer.hpp) | Type-erased deferred commands |
| [`schedule.hpp`](code/ecs/include/swelter/schedule.hpp) | Systems, their access sets and singletons |
| [`entity_table.hpp`](code/ecs/include/swelter/entity_table.hpp) | Generational IDs, paging and the implicit free list |
| [`tests/`](tests/) | Tests, including instance counting to check that no object is lost or duplicated |

The public API is documented with Doxygen comments.

## Author

Raúl Hidalgo Nicolás

## License

MIT. See [LICENSE](LICENSE).

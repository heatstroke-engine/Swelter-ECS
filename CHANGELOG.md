# Changelog

All notable changes to Swelter are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project
adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html). While the major version is 0,
a new minor version may break the API.

## [0.1.1] - 2026-12-12

### Fixed

- Clang 18 crashed compiling `Schedule::add` (a compiler bug with a lambda inside a pack expansion
  inside another lambda, in the constructor of `SystemNode`). The code is written another way and
  does the same.

### Added

- Continuous integration with GitHub Actions: tests with GCC 14 and Clang 18 on Linux, and MSVC and
  MinGW-w64 GCC on Windows, in debug and release with warnings as errors. Each job also installs
  Swelter and builds a program that uses it through `find_package`, without exceptions. Swelter is
  now tested with GCC 14.2 and Clang 18.1 on Ubuntu 24.04, besides GCC 16.2 (MinGW-w64 UCRT),
  MSVC 19.52 and Clang 22.1 (clang-cl) on Windows.

## [0.1.0] - 2026-12-12

First public release: the single-threaded archetype ECS (phase 2 of the project). The design
decisions behind each feature are in [`log/design/decisions.md`](log/design/decisions.md).

### Added

- **Archetype storage.** Entities with the same set of components live together in fixed-size
  16 KB chunks with SoA layout and 64-byte aligned columns. The chunk size can be changed at
  compile time with `SWELTER_CHUNK_KB`.
- **Open component types.** Any C++ type that satisfies the `Component` concept can be used
  without registering it first. Empty types are tags and are part of the archetype.
- **Entities.** 64-bit handles (index + generation) that detect stale entities, and a paged
  entity table with no hashing.
- **World.** `create`, `destroy`, `add`, `remove`, `get` and `has`. Adding or creating with several
  components at once (a bundle) moves the entity only once, following cached edges of the
  archetype graph.
- **Queries.** `world.query<T, const U, With<V>, Without<W>>()`, iterated per entity with `each`
  or per chunk with `eachChunk`. A query caches archetypes, not entities, so structural changes
  never touch it.
- **Command buffers.** Structural changes recorded while iterating and applied later.
- **Systems.** `Schedule` runs systems in registration order. A system is a callable that
  receives its query, its command buffer and a `const World&`, and records which components
  it reads and writes, ready for the parallel scheduler of the next phase.
- **Singletons.** One object per type and world, created with `emplaceSingleton`. A system
  declares them with `Singleton<const T>` (read) or `Singleton<T>` (write) and receives them as
  parameters. Their addresses never change.
- **Assertions.** `SWELTER_ASSERT`, `SWELTER_RUN_TIME_ASSERT` and `SWELTER_WARN`, enabled by
  `SWELTER_DEBUG` (by default, when `NDEBUG` is not defined). The handlers can be replaced with
  `setAssertHandler` and `setWarningHandler`. Swelter doesn't use exceptions.
- **CMake package.** Header-only target `Swelter::Swelter` (requires C++23), usable with
  `add_subdirectory`, `FetchContent` or `find_package(Swelter 0.1)` after `cmake --install`.
- **Version macros** in `swelter/version.hpp`: `SWELTER_VERSION_MAJOR`, `_MINOR`, `_PATCH`,
  `SWELTER_VERSION` and `SWELTER_VERSION_STRING`.

### Performance

Measured with Google Benchmark against EnTT v4.0.0 (each compiler against EnTT built with the
same compiler, pinned to a P-core). With 1M entities Swelter is faster in 14 of 21 tests with
GCC, 16 with MSVC and 15 with Clang. It is much faster iterating (`GAMESCENARIO` ×0.31–0.41 of
EnTT's time) and creating entities with several components (×0.20–0.31), and slower adding or
removing a single component (×2.1–3.4), the known cost of archetypes. Details in D-01 of
[`log/design/decisions.md`](log/design/decisions.md).

### Known limitations

- Single-threaded: the job system and the parallel scheduler are the next phase. The component
  registry and the chunk pool are global and not thread-safe.
- A component type must be movable with a `noexcept` move.
- Tested with GCC 16.2 (MinGW-w64 UCRT), MSVC 19.52 and Clang 22.1 (clang-cl) on Windows.

[0.1.1]: https://github.com/heatstroke-engine/Swelter-ECS/releases/tag/v0.1.1
[0.1.0]: https://github.com/heatstroke-engine/Swelter-ECS/releases/tag/v0.1.0

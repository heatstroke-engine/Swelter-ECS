/**
 * @file main.cpp
 * @brief A program that uses Swelter as an installed package, built by the CI.
 *
 * It is the example of the README. The CI installs Swelter, finds it with find_package and builds
 * this program without exceptions, in Debug (SWELTER_DEBUG=1) and Release (SWELTER_DEBUG=0).
 * Returns 0 if the result is the expected one.
 */

#include <swelter.hpp>

#include <cmath>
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
    std::printf("Swelter %s: sum of x = %g, boss alive = %d\n", SWELTER_VERSION_STRING, sum, world.isLive(boss));

    // 1000 entities moved 60 frames at 1/60 per frame: x = 1 each.
    const bool ok = std::fabs(sum - 1000.f) < 0.1f && !world.isLive(boss);
    return ok ? 0 : 1;
}

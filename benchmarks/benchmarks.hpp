#pragma once
#include <swelter.hpp>

#include <cstddef>
#include <span>

/*
    Dummy CMPs. They must be the same as in enttbenchmarks.hpp, so both ECS move the same data.
*/
struct CTransform
{
    float x {0.F};
    float y {0.F};
};
struct CPhysics
{
    float vx {0.F};
    float vy {0.F};
};
struct CRender
{
    char sprite {'@'};
};
struct CHealth
{
    int hp {100};
};
template<std::size_t X>
struct CGeneric
{
    std::size_t x = X;
};
/*
    Dummy TAgs. In Swelter a tag is an empty component: it is part of the archetype but has no column.
*/
struct TPlayer{};
struct TEnemy{};
struct TBullet{};

using World = Swelter::World;
using Entity = Swelter::Entity;

/*
    Systems.
    A system keeps the query with its terms, so building the system = registering it (the EnTT
    equivalent is creating its group). The query caches archetypes, not entities: structural changes
    never touch it, and it picks up the new archetypes the next time it iterates.
    Read-only terms are const, like in the EnTT groups.

    The query points to its world: a system must be destroyed before its world.

    step() is the work of one entity. update() (each), updateChunk() (eachChunk) and the Schedule
    version (BM_GAMESCENARIO_SCHEDULE) all call it, so every variant does exactly the same work.
*/
struct PhysicsSystem
{
    explicit PhysicsSystem(World& w) :
        query(w.query<const CPhysics, CTransform>())
    {
    }

    static void step(const CPhysics& phy, CTransform& tra) noexcept
    {
        tra.x += phy.vx;
        tra.y += phy.vy;
    }

    void update() noexcept
    {
        query.each([](const CPhysics& phy, CTransform& tra){
            step(phy, tra);
        });
    }

    void updateChunk() noexcept
    {
        query.eachChunk([](std::span<const Entity>, std::span<const CPhysics> phy, std::span<CTransform> tra){
            for(std::size_t i{}; i < phy.size(); ++i)
            {
                step(phy[i], tra[i]);
            }
        });
    }

    Swelter::Query<const CPhysics, CTransform> query;
};

struct RenderSystem
{
    explicit RenderSystem(World& w) :
        query(w.query<CRender>())
    {
    }

    static void step(CRender& ren) noexcept
    {
        ren.sprite = 'x';
    }

    void update() noexcept
    {
        query.each([](CRender& ren){
            step(ren);
        });
    }

    void updateChunk() noexcept
    {
        query.eachChunk([](std::span<const Entity>, std::span<CRender> ren){
            for(std::size_t i{}; i < ren.size(); ++i)
            {
                step(ren[i]);
            }
        });
    }

    Swelter::Query<CRender> query;
};

struct HealthSystem
{
    explicit HealthSystem(World& w) :
        query(w.query<CHealth, const CTransform>())
    {
    }

    static void step(CHealth& hea, const CTransform&) noexcept
    {
        --hea.hp;
    }

    void update() noexcept
    {
        query.each([](CHealth& hea, const CTransform& tra){
            step(hea, tra);
        });
    }

    void updateChunk() noexcept
    {
        query.eachChunk([](std::span<const Entity>, std::span<CHealth> hea, std::span<const CTransform> tra){
            for(std::size_t i{}; i < hea.size(); ++i)
            {
                step(hea[i], tra[i]);
            }
        });
    }

    Swelter::Query<CHealth, const CTransform> query;
};

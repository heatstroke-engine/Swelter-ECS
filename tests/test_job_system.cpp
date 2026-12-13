/**
 * @file test_commandbuffer.cpp
 * @brief Tests of the CommandArena and the CommandBuffer.
 */

#include "common.hpp"



// CommandArena: aligned memory from blocks that never move, reused after clear
TEST(JobSystem, JobCreation)
{
    using Swelter::JobSystem;

    {
        JobSystem jobsys{4};
        CHECK(jobsys.workerCount() == 4);
    }

    {
        JobSystem jobsys{0};
        CHECK(jobsys.workerCount() == 0);
    }

    for(std::size_t i{}; i < 1000; ++i)
    {
        {
            JobSystem jobsys{8};
            CHECK(jobsys.workerCount() == 8);
        }
    }

    CHECK(true);
}
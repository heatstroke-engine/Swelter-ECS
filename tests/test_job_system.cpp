/**
 * @file test_job_system.cpp
 * @brief Tests of the JobSystem
 */

#include "common.hpp"



// JobSystem: Create and destroy Jobsystems with 0, 4 and 8 workers.
TEST(JobSystem, StartAndStop)
{
    using Swelter::JobSystem;

    {
        JobSystem jobsys{4};
        CHECK(jobsys.workerCount() == 4);
    }
}

TEST(JobSystem, ZeroWorkers)
{
    using Swelter::JobSystem;

    {
        JobSystem jobsys{0};
        CHECK(jobsys.workerCount() == 0);
    }
}

TEST(JobSystem, CreateDestroyManyTimes)
{
    using Swelter::JobSystem;

    for(std::size_t i{}; i < 200; ++i)
    {   
        JobSystem jobsys{8};
        CHECK(jobsys.workerCount() == 8);
    }
}
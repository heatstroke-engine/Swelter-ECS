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


TEST(JobSystem, RunsAllJobs)
{
    using Swelter::JobSystem;
    using Swelter::Job;
    std::atomic<std::size_t> counter{0};

    {
        JobSystem jobsys{4};
        
        for(std::uint32_t i {}; i < 1000; ++i)
        {
            Job job{
            [](void* ctx, std::uint32_t begin, std::uint32_t end){
                auto* c = static_cast<std::atomic<std::size_t>*>(ctx);
                c->fetch_add(end - begin);
            },
            &counter,
            i,
            i + 1
            };
            jobsys.submit(job);
        }
        
    }
    CHECK(counter == 1000);

}

TEST(JobSystem, HappensBefore)
{
    using Swelter::JobSystem;
    using Swelter::Job;
    std::vector<std::size_t> vec;
    vec.resize(1000);

    {
        JobSystem jobsys{4};
        
        for(std::uint32_t i {}; i < 1000; ++i)
        {
            Job job{
            [](void* ctx, std::uint32_t begin, std::uint32_t end){
                auto& v = *static_cast<std::vector<std::size_t>*>(ctx);
                for(std::uint32_t k {begin}; k < end; ++k)
                {
                    v[k] = k * 2;
                }
            },
            &vec,
            i,
            i + 1
            };
            jobsys.submit(job);
        }
        
    }
    for(std::uint32_t i {}; i < 1000; ++i)
    {
        CHECK(vec[i] == i * 2);
    }

}

TEST(JobSystem, FIFO)
{
    using Swelter::JobSystem;
    using Swelter::Job;
    std::vector<std::size_t> vec;
    vec.reserve(1000);

    {
        JobSystem jobsys{1};
        
        for(std::uint32_t i {}; i < 1000; ++i)
        {
            Job job{
            [](void* ctx, std::uint32_t begin, std::uint32_t end){
                auto& v = *static_cast<std::vector<std::size_t>*>(ctx);
                for(std::uint32_t k {begin}; k < end; ++k)
                {
                    v.push_back(k);
                }
            },
            &vec,
            i,
            i + 1
            };
            jobsys.submit(job);
        }
        
    }
    
    REQUIRE(vec.size() == 1000);
    for(std::uint32_t i {}; i < 1000; ++i)
    {
        CHECK(vec[i] == i);
    }

}

TEST(JobSystem, SubmitFromManyThreads)
{
    using Swelter::JobSystem;
    using Swelter::Job;
    std::atomic<std::size_t> counter{0};

    {
        JobSystem jobsys{4};
        auto&& F = [&]{for(std::uint32_t i {}; i < 250; ++i)
        {
            Job job{
            [](void* ctx, std::uint32_t begin, std::uint32_t end){
                auto* c = static_cast<std::atomic<std::size_t>*>(ctx);
                c->fetch_add(end - begin);
            },
            &counter,
            i,
            i + 1
            };
            jobsys.submit(job);
        }};
        std::thread j1(F);
        std::thread j2(F);
        std::thread j3(F);
        std::thread j4(F);
        j1.join();
        j2.join();
        j3.join();
        j4.join();
    }

    CHECK(counter == 1000);
}
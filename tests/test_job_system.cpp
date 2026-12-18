/**
 * @file test_job_system.cpp
 * @brief Tests of the JobSystem.
 */

#include "common.hpp"

#include <atomic>
#include <mutex>
#include <utility>
#include <thread>

using Swelter::Job;
using Swelter::JobCounter;
using Swelter::JobSystem;

namespace
{
    // Job function: adds the size of its range to the std::atomic<std::uint32_t> in ctx
    void addRangeSize(void* ctx, std::uint32_t begin, std::uint32_t end)
    {
        static_cast<std::atomic<std::uint32_t>*>(ctx)->fetch_add(end - begin);
    }

    // Job function: writes k * 2 in each position k of its range of the std::vector in ctx
    void writeDouble(void* ctx, std::uint32_t begin, std::uint32_t end)
    {
        auto& v = *static_cast<std::vector<std::uint32_t>*>(ctx);
        for(std::uint32_t k {begin}; k < end; ++k)
        {
            v[k] = k * 2;
        }
    }

    // Context of blockUntilOpen: the jobs count themselves in started and spin until open is true
    struct Gate
    {
        std::atomic<bool> open{false};
        std::atomic<std::uint32_t> started{0};
    };

    // Job function: marks itself as started and blocks its thread until the Gate in ctx opens
    void blockUntilOpen(void* ctx, std::uint32_t, std::uint32_t)
    {
        auto& gate = *static_cast<Gate*>(ctx);
        gate.started.fetch_add(1);
        while(!gate.open.load())
        {
            std::this_thread::yield();
        }
    }

    // Waits until n jobs of the gate are running in the workers. Without this, the thread that
    // calls wait could take a blocked job from the queue itself and never return.
    void waitUntilStarted(const Gate& gate, std::uint32_t n)
    {
        while(gate.started.load() < n)
        {
            std::this_thread::yield();
        }
    }

    // Context of recordThread: the thread every job should run on, and how many ran on another one
    struct ThreadCheck
    {
        std::thread::id expected;
        std::atomic<std::uint32_t> other_thread{0};
    };

    // Job function: counts the job if it doesn't run on the expected thread
    void recordThread(void* ctx, std::uint32_t, std::uint32_t)
    {
        auto& check = *static_cast<ThreadCheck*>(ctx);
        if(std::this_thread::get_id() != check.expected)
        {
            check.other_thread.fetch_add(1);
        }
    }

    // Sums 0..n-1 with jobs whose data and counter live in this function: after wait
    // no job uses them anymore, so they can be destroyed when it returns.
    std::uint32_t sumWithLocalContext(JobSystem& jobsys, std::uint32_t n)
    {
        std::vector<std::uint32_t> values(n);
        for(std::uint32_t i {}; i < n; ++i)
        {
            values[i] = i;
        }
        struct Context
        {
            const std::vector<std::uint32_t>* values;
            std::atomic<std::uint32_t> sum{0};
        } context{&values};

        JobCounter counter;
        for(std::uint32_t i {}; i < n; i += 10)
        {
            Job job{
            [](void* ctx, std::uint32_t begin, std::uint32_t end){
                auto& c = *static_cast<Context*>(ctx);
                for(std::uint32_t k {begin}; k < end; ++k)
                {
                    c.sum.fetch_add((*c.values)[k]);
                }
            },
            &context,
            i,
            std::min(i + 10, n)
            };
            jobsys.submit(job, counter);
        }
        jobsys.wait(counter);
        return context.sum.load();
    }
}

// JobSystem: Create and destroy Jobsystems with 0, 4 and 8 workers.
TEST(JobSystem, StartAndStop)
{
    {
        JobSystem jobsys{4};
        CHECK(jobsys.workerCount() == 4);
    }
}

TEST(JobSystem, ZeroWorkers)
{
    {
        JobSystem jobsys{0};
        CHECK(jobsys.workerCount() == 0);
    }
}

TEST(JobSystem, CreateDestroyManyTimes)
{
    for(std::size_t i{}; i < 200; ++i)
    {
        JobSystem jobsys{8};
        CHECK(jobsys.workerCount() == 8);
    }
}

// Every submitted job runs, and wait returns when the last one has finished, with the pool still alive
TEST(JobSystem, RunsAllJobs)
{
    std::atomic<std::uint32_t> sum{0};
    JobSystem jobsys{4};
    JobCounter counter;

    for(std::uint32_t i {}; i < 1000; ++i)
    {
        jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, counter);
    }
    jobsys.wait(counter);

    CHECK(sum == 1000);
    CHECK(counter.pending == 0);
}

// What the jobs write in non-atomic memory is visible after wait (TSan checks there is no race)
TEST(JobSystem, HappensBefore)
{
    std::vector<std::uint32_t> vec(1000);
    JobSystem jobsys{4};
    JobCounter counter;

    for(std::uint32_t i {}; i < 1000; ++i)
    {
        jobsys.submit(Job{writeDouble, &vec, i, i + 1}, counter);
    }
    jobsys.wait(counter);

    for(std::uint32_t i {}; i < 1000; ++i)
    {
        CHECK(vec[i] == i * 2);
    }
}

// With 0 workers the only thread taking jobs is the one in wait, so they run in the order they were submitted
TEST(JobSystem, FIFO)
{
    std::vector<std::uint32_t> vec;
    vec.reserve(1000);
    JobSystem jobsys{0};
    JobCounter counter;

    for(std::uint32_t i {}; i < 1000; ++i)
    {
        Job job{
        [](void* ctx, std::uint32_t begin, std::uint32_t end){
            auto& v = *static_cast<std::vector<std::uint32_t>*>(ctx);
            for(std::uint32_t k {begin}; k < end; ++k)
            {
                v.push_back(k);
            }
        },
        &vec,
        i,
        i + 1
        };
        jobsys.submit(job, counter);
    }
    jobsys.wait(counter);

    REQUIRE(vec.size() == 1000);
    for(std::uint32_t i {}; i < 1000; ++i)
    {
        CHECK(vec[i] == i);
    }
}

// Several threads submit to the same pool and the same counter at the same time
TEST(JobSystem, SubmitFromManyThreads)
{
    std::atomic<std::uint32_t> sum{0};
    JobSystem jobsys{4};
    JobCounter counter;

    auto submitter = [&]{
        for(std::uint32_t i {}; i < 250; ++i)
        {
            jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, counter);
        }
    };
    std::thread t1(submitter);
    std::thread t2(submitter);
    std::thread t3(submitter);
    std::thread t4(submitter);
    t1.join();
    t2.join();
    t3.join();
    t4.join();
    jobsys.wait(counter);

    CHECK(sum == 1000);
    CHECK(counter.pending == 0);
}

// The destructor runs the jobs still in the queue before stopping the workers.
// The data and the counter are declared before the pool, so they outlive it.
TEST(JobSystem, DestructorRunsPendingJobs)
{
    std::atomic<std::uint32_t> sum{0};
    JobCounter counter;
    {
        JobSystem jobsys{2};
        for(std::uint32_t i {}; i < 1000; ++i)
        {
            jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, counter);
        }
    }

    CHECK(sum == 1000);
    CHECK(counter.pending == 0);
}

// With 0 workers nobody takes jobs until wait, so the destructor runs the queue itself
TEST(JobSystem, DestructorRunsPendingJobsZeroWorkers)
{
    ThreadCheck check;
    check.expected = std::this_thread::get_id();
    std::atomic<std::uint32_t> sum{0};
    JobCounter counter;
    {
        JobSystem jobsys{0};
        for(std::uint32_t i {}; i < 1000; ++i)
        {
            jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, counter);
        }
        jobsys.submit(Job{recordThread, &check, 0, 1}, counter);
        CHECK(counter.pending == 1001);     // nothing has run yet
    }

    CHECK(sum == 1000);
    CHECK(counter.pending == 0);
    CHECK(check.other_thread == 0);         // they ran on the thread that destroyed the pool
}

// wait on a counter that never had jobs returns at once
TEST(JobSystem, WaitOnUnusedCounter)
{
    JobSystem jobsys{2};
    JobCounter counter;
    jobsys.wait(counter);
    CHECK(counter.pending == 0);
}

// The same counter is reused for many rounds: each wait returns only when its round has finished
TEST(JobSystem, ReuseCounter)
{
    std::vector<std::uint32_t> vec(100);
    JobSystem jobsys{4};
    JobCounter counter;

    for(std::uint32_t round {}; round < 100; ++round)
    {
        std::fill(vec.begin(), vec.end(), 0u);
        for(std::uint32_t i {}; i < 100; ++i)
        {
            jobsys.submit(Job{writeDouble, &vec, i, i + 1}, counter);
        }
        jobsys.wait(counter);

        REQUIRE(counter.pending == 0);
        bool all_written = true;
        for(std::uint32_t i {}; i < 100; ++i)
        {
            all_written = all_written && vec[i] == i * 2;
        }
        REQUIRE(all_written, "a round ended with jobs still running");
    }
}

// The context of the jobs can be local to a function that waits before returning
TEST(JobSystem, LocalContext)
{
    JobSystem jobsys{4};
    for(std::uint32_t round {}; round < 50; ++round)
    {
        REQUIRE(sumWithLocalContext(jobsys, 1000) == 999 * 1000 / 2);
    }
}

// wait only waits for the jobs of its counter: two jobs of A stay blocked on a gate in two
// workers, and wait(B) returns while A is still pending
TEST(JobSystem, IndependentCounters)
{
    Gate gate;
    std::atomic<std::uint32_t> sum{0};
    JobSystem jobsys{4};       // more workers than blocked jobs, so B can also run in the workers
    JobCounter a;
    JobCounter b;

    for(std::uint32_t i {}; i < 2; ++i)
    {
        jobsys.submit(Job{blockUntilOpen, &gate, 0, 1}, a);
    }
    waitUntilStarted(gate, 2);  // both A jobs are in workers, not in the queue
    for(std::uint32_t i {}; i < 100; ++i)
    {
        jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, b);
    }

    jobsys.wait(b);
    CHECK(sum == 100);
    CHECK(a.pending == 2);

    gate.open.store(true);
    jobsys.wait(a);
    CHECK(a.pending == 0);
}

// With 0 workers, wait runs every job itself
TEST(JobSystem, ZeroWorkersRuns)
{
    std::atomic<std::uint32_t> sum{0};
    JobSystem jobsys{0};
    JobCounter counter;

    for(std::uint32_t i {}; i < 1000; ++i)
    {
        jobsys.submit(Job{addRangeSize, &sum, i, i + 1}, counter);
    }
    jobsys.wait(counter);

    CHECK(sum == 1000);
    CHECK(counter.pending == 0);
}

// With 0 workers, every job runs on the thread that calls wait
TEST(JobSystem, ZeroWorkersRunOnWaitingThread)
{
    ThreadCheck check;
    check.expected = std::this_thread::get_id();
    JobSystem jobsys{0};
    JobCounter counter;

    for(std::uint32_t i {}; i < 100; ++i)
    {
        jobsys.submit(Job{recordThread, &check, i, i + 1}, counter);
    }
    jobsys.wait(counter);

    CHECK(counter.pending == 0);
    CHECK(check.other_thread == 0);
}

// The thread that waits helps: the only worker is blocked, so the jobs of B can only finish
// because wait(B) runs them. Before step 4 this test would hang.
TEST(JobSystem, WaitHelps)
{
    Gate gate;
    ThreadCheck check;
    check.expected = std::this_thread::get_id();
    JobSystem jobsys{1};
    JobCounter a;
    JobCounter b;

    jobsys.submit(Job{blockUntilOpen, &gate, 0, 1}, a);
    waitUntilStarted(gate, 1);  // the worker is now blocked
    for(std::uint32_t i {}; i < 100; ++i)
    {
        jobsys.submit(Job{recordThread, &check, i, i + 1}, b);
    }

    jobsys.wait(b);
    CHECK(b.pending == 0);
    CHECK(check.other_thread == 0);     // all of B ran on this thread
    CHECK(a.pending == 1);              // and the worker is still blocked

    gate.open.store(true);
    jobsys.wait(a);
    CHECK(a.pending == 0);
}

namespace
{
    // Calls parallelFor over [0, n) with batches of batch_size and checks that every index is
    // visited exactly once. Returns false at the first index visited 0 or 2+ times.
    bool visitsEachIndexOnce(JobSystem& jobsys, std::uint32_t n, std::uint32_t batch_size)
    {
        std::vector<std::atomic<std::uint32_t>> visits(n);
        jobsys.parallelFor(n, batch_size, [&visits](std::uint32_t begin, std::uint32_t end){
            for(std::uint32_t k {begin}; k < end; ++k)
            {
                visits[k].fetch_add(1);
            }
        });
        for(std::uint32_t k {}; k < n; ++k)
        {
            if(visits[k].load() != 1)
            {
                return false;
            }
        }
        return true;
    }
}

// Every index of [0, n) is visited exactly once, for empty ranges, ranges smaller than a batch,
// multiples of the batch and not, and with 0, 1 and 4 workers
TEST(JobSystem, ParallelForVisitsEachIndexOnce)
{
    for(std::uint32_t workers : {0u, 1u, 4u})
    {
        JobSystem jobsys{workers};
        for(std::uint32_t n : {0u, 1u, 3u, 4u, 5u, 10u, 16u, 1000u, 1001u})
        {
            REQUIRE(visitsEachIndexOnce(jobsys, n, 4), "an index was visited 0 or several times");
        }
    }
}

// The batches are [0, 4), [4, 8) and [8, 10): consecutive, the last one shorter
TEST(JobSystem, ParallelForBatches)
{
    JobSystem jobsys{4};
    std::mutex mutex;
    using Range = std::pair<std::uint32_t, std::uint32_t>;     // CHECK is a macro: Range(a, b) keeps its comma inside parentheses
    std::vector<Range> ranges;

    jobsys.parallelFor(10, 4, [&](std::uint32_t begin, std::uint32_t end){
        std::lock_guard lock(mutex);
        ranges.emplace_back(begin, end);
    });

    std::ranges::sort(ranges);
    REQUIRE(ranges.size() == 3);
    CHECK(ranges[0] == Range(0, 4));
    CHECK(ranges[1] == Range(4, 8));
    CHECK(ranges[2] == Range(8, 10));
}

// A range that fits in one batch runs directly on the calling thread, as a single call
TEST(JobSystem, ParallelForSingleBatchRunsInline)
{
    JobSystem jobsys{4};
    const std::thread::id caller = std::this_thread::get_id();
    std::uint32_t calls {0};
    bool same_thread = true;

    jobsys.parallelFor(4, 4, [&](std::uint32_t begin, std::uint32_t end){
        ++calls;                                            // not atomic: only this thread runs it
        same_thread = same_thread && std::this_thread::get_id() == caller;
        CHECK(begin == 0);
        CHECK(end == 4);
    });

    CHECK(calls == 1);
    CHECK(same_thread);
}

// The callable can be a temporary, a named lambda or a const lambda, and can capture by reference
TEST(JobSystem, ParallelForCallables)
{
    JobSystem jobsys{4};
    std::vector<std::uint32_t> values(1000);
    for(std::uint32_t i {}; i < 1000; ++i)
    {
        values[i] = i;
    }
    std::atomic<std::uint32_t> sum{0};

    auto add = [&](std::uint32_t begin, std::uint32_t end){
        std::uint32_t local {0};
        for(std::uint32_t k {begin}; k < end; ++k)
        {
            local += values[k];
        }
        sum.fetch_add(local);
    };
    const auto& const_add = add;

    jobsys.parallelFor(1000, 64, add);                     // named lambda
    jobsys.parallelFor(1000, 64, const_add);               // const lambda
    jobsys.parallelFor(1000, 64, [&](std::uint32_t begin, std::uint32_t end){ add(begin, end); });   // temporary

    CHECK(sum == 3 * (999 * 1000 / 2));
}

// Two threads call parallelFor on the same pool at the same time: each one waits only for its
// own batches, because each call has its own counter
TEST(JobSystem, ParallelForFromTwoThreads)
{
    JobSystem jobsys{4};
    bool ok_a = true;
    bool ok_b = true;

    std::thread a([&]{
        for(std::uint32_t round {}; round < 50; ++round)
        {
            ok_a = ok_a && visitsEachIndexOnce(jobsys, 1000, 16);
        }
    });
    std::thread b([&]{
        for(std::uint32_t round {}; round < 50; ++round)
        {
            ok_b = ok_b && visitsEachIndexOnce(jobsys, 777, 10);
        }
    });
    a.join();
    b.join();

    CHECK(ok_a);
    CHECK(ok_b);
}

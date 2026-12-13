#pragma once

#include <swelter/assert.hpp>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector> 
#include <condition_variable> 
#include <cstdint>
#include <deque>

namespace Swelter
{
    struct Job
    {
        void (*fn)(void* ctx, std::uint32_t begin, std::uint32_t end);
        void* ctx;
        std::uint32_t begin;
        std::uint32_t end;
    };

    class JobSystem
    {
        public:
            explicit JobSystem(const std::uint32_t worker_count);
            ~JobSystem();

            void submit(const Job& job);

            std::uint32_t workerCount() const noexcept;

            JobSystem(const JobSystem&) = delete;
            JobSystem& operator=(const JobSystem&) = delete;


        private:
            void workerLoop();

            std::vector<std::thread> workers;
            std::deque<Job> queue;
            std::mutex mutex;
            std::condition_variable wake;
            bool stop {false};
    };

    inline JobSystem::JobSystem(const std::uint32_t worker_count)
    {
        workers.reserve(worker_count);

        for(std::uint32_t i {}; i < worker_count; ++i)
        {
            workers.emplace_back([this]{ workerLoop(); });
        }
    }

    inline JobSystem::~JobSystem()
    {
        {
            std::lock_guard lock(mutex);
            stop = true;
        }
        wake.notify_all();

        for(std::thread& t : workers)
        {
            t.join();
        }
    }

    inline void JobSystem::submit(const Job& job)
    {
        {
            std::lock_guard lock(mutex);
            SWELTER_ASSERT(!stop, "Submitting a job to a pool that is being destroyed.");
            queue.push_back(job);
        }
        wake.notify_one();
    }

    inline std::uint32_t JobSystem::workerCount() const noexcept
    {
        return static_cast<std::uint32_t>(workers.size());
    }

    inline void JobSystem::workerLoop()
    {
        while(true)
        {
            Job job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [this] {return stop || !queue.empty();});

                if(queue.empty())
                {
                    return;
                }

                job = queue.front();
                queue.pop_front();
            }
            job.fn(job.ctx, job.begin, job.end);
        }
    }

} // namespace Swelter
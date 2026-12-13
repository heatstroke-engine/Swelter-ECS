#pragma once

#include <atomic>
#include <mutex>
#include <thread>
#include <vector> 
#include <condition_variable> 
#include <cstdint>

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

            JobSystem(const JobSystem&) = delete;
            JobSystem& operator=(const JobSystem&) = delete;

            std::uint32_t workerCount() const noexcept;

        private:
            void workerLoop();

            std::vector<std::thread> workers;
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

    inline std::uint32_t JobSystem::workerCount() const noexcept
    {
        return static_cast<std::uint32_t>(workers.size());
    }

    inline void JobSystem::workerLoop()
    {
        std::unique_lock lock(mutex);
        wake.wait(lock, [this] { return stop; });
    }

} // namespace Swelter
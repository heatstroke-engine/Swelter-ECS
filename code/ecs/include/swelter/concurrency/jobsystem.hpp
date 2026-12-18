#pragma once

#include <swelter/assert.hpp>
#include <swelter/config.hpp>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector> 
#include <condition_variable> 
#include <cstdint>
#include <deque>
#include <memory>

namespace Swelter
{
    #ifdef _MSC_VER
        #pragma warning(push)
        #pragma warning(disable: 4324)
    #endif
    struct alignas(CACHE_LINE_SIZE) JobCounter
    {
        std::atomic<std::uint32_t> pending{ 0 };

        #if SWELTER_DEBUG
            ~JobCounter()
            {
                SWELTER_ASSERT(pending == 0, "JobCounter deleted with pending jobs.");
            }
        #endif
    };
    #ifdef _MSC_VER
        #pragma warning(pop)
    #endif

    struct Job
    {
        void (*fn)(void* ctx, std::uint32_t begin, std::uint32_t end);
        void* ctx;
        std::uint32_t begin;
        std::uint32_t end;
        JobCounter* counter {nullptr};

        void operator()()
        {
            fn(ctx, begin, end);
        }
    };

    class JobSystem
    {
        friend struct std::default_delete<JobSystem>;

        public:
            #ifdef SWELTER_TEST
                explicit JobSystem(const std::uint32_t worker_count);
                ~JobSystem();
            #endif

            inline static void initialize(const std::uint32_t worker_count)
            {
                SWELTER_ASSERT(instance == nullptr, "Already one JobSystem instance.");

                instance.reset(new JobSystem(worker_count));
            }
            inline static void shutdown()
            {
                SWELTER_ASSERT(instance != nullptr, "JobSystem instance is nullptr");

                instance.reset(nullptr);
            }

            inline static JobSystem& get()
            {
                SWELTER_ASSERT(instance != nullptr, "Get called on a null instance");

                return *instance;
            }
            void submit(Job job, JobCounter& counter);

            void wait(const JobCounter& counter);

            std::uint32_t workerCount() const noexcept;

            JobSystem(const JobSystem&) = delete;
            JobSystem& operator=(const JobSystem&) = delete;


        private:
            #ifndef SWELTER_TEST
                explicit JobSystem(const std::uint32_t worker_count);
                ~JobSystem();
            #endif
            void enqueue(const Job& job);
            
            bool checkForJob(Job& job);

            void executeJob(Job&);

            void workerLoop();


            static std::unique_ptr<JobSystem> instance;

            std::vector<std::thread> workers;
            std::deque<Job> queue;
            std::mutex mutex;
            std::condition_variable wake;
            bool stop {false};
    };

    inline  std::unique_ptr<JobSystem> JobSystem::instance = nullptr;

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

        Job job;
        while(checkForJob(job))
        {
            executeJob(job);
        }
    }

    inline void JobSystem::enqueue(const Job& job)
    {
        {
            std::lock_guard lock(mutex);
            SWELTER_ASSERT(!stop, "Submitting a job to a pool that is being destroyed.");
            queue.push_back(job);
        }
        wake.notify_one();
    }

    inline void JobSystem::submit(Job job, JobCounter& counter)
    {
        job.counter = &counter;
        counter.pending.fetch_add(1);
        enqueue(job);
    }

    inline void JobSystem::wait(const JobCounter& counter)
    {
        while (counter.pending.load() != 0)
        {
            Job job;

            if(checkForJob(job))
            {
                executeJob(job);
            }
            else
            {
                std::this_thread::yield();
            }
        }
    }

    inline std::uint32_t JobSystem::workerCount() const noexcept
    {
        return static_cast<std::uint32_t>(workers.size());
    }

    inline bool JobSystem::checkForJob(Job& job)
    {
        bool job_avilable = false;

        {
            std::lock_guard lock(mutex);
            if(!queue.empty())
            {
                job = queue.front();
                queue.pop_front();
                job_avilable = true;
            }
        }

        return job_avilable;
    }

    inline void JobSystem::executeJob(Job& job)
    {
        SWELTER_ASSERT(job.counter != nullptr, "Job executed with a null JobCounter.");

        job();
        job.counter->pending.fetch_sub(1);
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
            
            executeJob(job);
        }
    }

} // namespace Swelter
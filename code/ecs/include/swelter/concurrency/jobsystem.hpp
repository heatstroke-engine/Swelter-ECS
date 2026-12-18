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
#include <type_traits>
#include <algorithm>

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

            /**
             * @brief Runs f over [0, n) split in batches of batch_size, and returns when all of them
             *        have finished.
             *
             * f is called as f(begin, end) once per batch, with consecutive batches [0, batch_size),
             * [batch_size, 2 * batch_size)... and a shorter last one. The batches depend only on n and
             * batch_size, not on the number of workers. If everything fits in one batch, f runs on the
             * calling thread without waking the workers. While it waits, the calling thread also runs
             * jobs (wait).
             * @param n Size of the range. With 0 nothing runs.
             * @param batch_size Maximum size of a batch. Must not be 0.
             * @param f Callable with signature void(std::uint32_t begin, std::uint32_t end). It is not
             *          copied: the jobs point to it, which is safe because parallelFor waits for them.
             */
            template<typename F>
            void parallelFor(std::uint32_t n, std::uint32_t batch_size, F&& f);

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

    template<typename F>
    inline void JobSystem::parallelFor(std::uint32_t n, std::uint32_t batch_size, F&& f)
    {
        SWELTER_ASSERT(batch_size != 0, "parallelFor called with a batch_size of 0.");

        if(n == 0)
        {
            return;
        }

        // A single batch: not worth waking the workers, run it on this thread
        if(n <= batch_size)
        {
            f(0, n);
            return;
        }

        // Trampoline: a function pointer without captures that knows the type of f. ctx is the
        // address of f; f lives in the caller until wait returns, so the jobs can point to it.
        using Callable = std::remove_reference_t<F>;
        const auto trampoline = [](void* ctx, std::uint32_t begin, std::uint32_t end){
            (*static_cast<Callable*>(ctx))(begin, end);
        };
        // f may be const: the const is only removed to store it in ctx, and the trampoline
        // casts back to Callable, which is const again in that case. Nothing writes through it.
        void* const ctx = const_cast<void*>(static_cast<const void*>(std::addressof(f)));

        JobCounter counter{};
        std::uint32_t start = 0;
        while(start < n)
        {
            // n - start can't overflow (start < n), start + length is at most n
            const std::uint32_t length = std::min(n - start, batch_size);
            submit(Job{trampoline, ctx, start, start + length}, counter);
            start += length;
        }
        wait(counter);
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
#pragma once

/**
 * @file jobsystem.hpp
 * @brief Job system: a pool of worker threads with a shared job queue, counters to wait for groups
 *        of jobs, and parallelFor (D-10, D-15).
 */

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
    /**
     * @brief Number of pending jobs of a group, used to wait for them (JobSystem::wait).
     *
     * JobSystem::submit adds 1 before the job is queued, and the thread that runs the job subtracts 1
     * as the very last thing it does with it, so the count can't reach 0 while a job of the group
     * is still running. Several threads can submit to the same counter at the same time, and a
     * counter can be reused for several rounds.
     *
     * Aligned to its own cache line: every job of the group writes it, and sharing the line with other
     * data would slow that data down on every core (false sharing). Not copyable, like the atomic.
     * @warning It must outlive every job submitted with it: wait on it before destroying it. In debug
     *          builds the destructor checks that no job is pending.
     */
    struct alignas(CACHE_LINE_SIZE) JobCounter
    {
        std::atomic<std::uint32_t> pending{ 0 };    ///< Jobs submitted with this counter that haven't finished yet.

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

    /**
     * @brief A unit of work: a function, its context and a range [begin, end).
     *
     * fn is a plain function pointer, so it can't capture: everything it needs comes through ctx.
     * Whatever ctx points to must live until the wait on the counter of the job returns.
     */
    struct Job
    {
        void (*fn)(void* ctx, std::uint32_t begin, std::uint32_t end);     ///< Function to run, called as fn(ctx, begin, end).
        void* ctx;                                                          ///< Data of the job, owned by whoever submits it.
        std::uint32_t begin;                                                ///< First index of the range of the job.
        std::uint32_t end;                                                  ///< One past the last index of the range of the job.
        JobCounter* counter {nullptr};                                      ///< Counter of the group of the job. JobSystem::submit sets it.

        /**
         * @brief Runs the job: fn(ctx, begin, end).
         */
        void operator()()
        {
            fn(ctx, begin, end);
        }
    };

    /**
     * @brief Pool of worker threads that run jobs from a shared FIFO queue (D-10, B2).
     *
     * There is one pool per process (D-15): the World starts it when the first World is created and
     * stops it when the last one is destroyed, and the code that uses it gets it with get(). Tests
     * create their own pools with the public constructor that SWELTER_TEST enables.
     *
     * The thread that waits for a group of jobs runs queued jobs meanwhile (D-10, C2), so the pool
     * also works with 0 workers: then every job runs on the thread that waits.
     *
     * Rules for the jobs:
     * - Whatever a job uses must live until the wait on its counter returns.
     * - A job can submit other jobs: with a counter of its own, waiting for them before it returns
     *   (for example a parallelFor inside a job), or with the counter of the job itself, without
     *   waiting.
     * - A job may only block on wait. Blocking on something that only another job can release (a
     *   mutex, a flag) can hang the pool: the job that releases it may be queued behind it.
     * - Wait for the jobs that submit other jobs before destroying the pool: submitting while it is
     *   being destroyed is an error.
     *
     * submit, wait and parallelFor are thread-safe, also from inside a job.
     * @warning A wait that runs a job which also waits nests on the same stack. With the shared FIFO
     *          queue a waiting thread takes the oldest job, often another parent instead of one of its
     *          children, so the nesting grows with the number of parent jobs in the queue (measured in
     *          D-10). Keep them in the tens. Work stealing (D-10, B3) removes this limit.
     */
    class JobSystem
    {
        friend struct std::default_delete<JobSystem>;

        public:
            #ifdef SWELTER_TEST
                /**
                 * @brief Starts worker_count worker threads. With 0, every job runs on a thread that waits.
                 * @note Public only in the tests (SWELTER_TEST), so they can create pools of any size.
                 */
                explicit JobSystem(const std::uint32_t worker_count);

                /**
                 * @brief Stops the pool: the workers run the jobs left in the queue and are joined. With 0
                 *        workers, the jobs left run on the calling thread.
                 * @note Public only in the tests (SWELTER_TEST).
                 */
                ~JobSystem();
            #endif

            /**
             * @brief Creates the pool of the process with worker_count workers (D-15).
             *
             * Called by the World when the first World is created. Asserts if the pool already exists.
             */
            inline static void initialize(const std::uint32_t worker_count)
            {
                SWELTER_ASSERT(instance == nullptr, "Already one JobSystem instance.");

                instance.reset(new JobSystem(worker_count));
            }
            /**
             * @brief Destroys the pool of the process (see ~JobSystem).
             *
             * Called by the World when the last World is destroyed. Asserts if there is no pool.
             */
            inline static void shutdown()
            {
                SWELTER_ASSERT(instance != nullptr, "JobSystem instance is nullptr");

                instance.reset(nullptr);
            }

            /**
             * @brief The pool of the process. Asserts if it doesn't exist (no World is alive).
             */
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

            /**
             * @brief Queues job, as part of the group of counter, to run on a worker or on a thread
             *        that waits.
             *
             * Adds 1 to counter before the job is queued, so a wait on counter can't return before the
             * job has finished.
             * @param job The job. Its counter is set to &counter.
             * @param counter Counter of the group. It must outlive the job.
             */
            void submit(Job job, JobCounter& counter);

            /**
             * @brief Returns when every job of counter has finished.
             *
             * While it waits, the calling thread runs queued jobs of any counter (D-10, C2), and yields
             * when the queue is empty. When it returns, everything the jobs of counter wrote is visible
             * to the calling thread.
             */
            void wait(const JobCounter& counter);

            /**
             * @brief Number of worker threads, not counting the threads that wait.
             */
            std::uint32_t workerCount() const noexcept;

            JobSystem(const JobSystem&) = delete;
            JobSystem& operator=(const JobSystem&) = delete;


        private:
            #ifndef SWELTER_TEST
                /**
                 * @brief Starts worker_count worker threads. With 0, every job runs on a thread that waits.
                 * @note Private (D-15): the pool is created only through initialize().
                 */
                explicit JobSystem(const std::uint32_t worker_count);

                /**
                 * @brief Stops the pool: the workers run the jobs left in the queue and are joined. With 0
                 *        workers, the jobs left run on the calling thread.
                 */
                ~JobSystem();
            #endif

            /**
             * @brief Pushes job to the back of the queue and wakes one worker.
             */
            void enqueue(const Job& job);

            /**
             * @brief Takes the oldest job of the queue, if there is one, without sleeping.
             * @return Whether a job was taken into @p job.
             */
            bool checkForJob(Job& job);

            /**
             * @brief Runs job and then subtracts 1 from its counter, the last thing done with the job.
             */
            void executeJob(Job&);

            /**
             * @brief Loop of a worker: sleeps until there are jobs or the pool stops, and runs the jobs
             *        outside the mutex. Returns when the pool stops and the queue is empty.
             */
            void workerLoop();

            static std::unique_ptr<JobSystem> instance;     ///< The pool of the process (D-15). nullptr while no World is alive.

            std::vector<std::thread> workers;               ///< Worker threads.
            std::deque<Job> queue;                          ///< Pending jobs, oldest first. Protected by mutex.
            std::mutex mutex;                               ///< Protects queue and stop.
            std::condition_variable wake;                   ///< Wakes the workers when a job is queued or the pool stops.
            bool stop {false};                              ///< Set by the destructor: the workers return once the queue is empty.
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

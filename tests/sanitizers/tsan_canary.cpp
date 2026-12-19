/**
 * @file tsan_canary.cpp
 * @brief A program with a data race on purpose, to check that ThreadSanitizer works in the CI.
 *
 * Two threads increment the same int without synchronization. Built with -fsanitize=thread,
 * ThreadSanitizer must report the race and the program must end with an error. The CI fails if
 * it doesn't: that would mean the TSan job is not checking anything (for example, if the
 * sanitizer stops working on the CI machines).
 *
 * It is not part of the tests: it only builds in the TSan job.
 */

#include <cstdio>
#include <thread>

int counter = 0;    // shared without synchronization: the race

int main()
{
    auto work = [] {
        for (int i = 0; i < 100000; ++i)
        {
            ++counter;
        }
    };

    std::thread a(work);
    std::thread b(work);
    a.join();
    b.join();

    std::printf("counter = %d\n", counter);
    return 0;
}

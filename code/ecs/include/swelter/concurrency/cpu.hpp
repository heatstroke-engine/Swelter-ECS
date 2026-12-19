#pragma once

/**
 * @file cpu.hpp
 * @brief Number of physical cores of the machine, used for the default size of the JobSystem (D-15).
 */

#include <cstdint>
#include <thread>

#if defined(_WIN32)
    // windows.h defines min and max as macros (they break std::min and std::max) and brings in most
    // of the Windows API. Turn both off, but only if the user hasn't decided already, and leave the
    // macros as they were afterwards.
    #ifndef NOMINMAX
        #define NOMINMAX
        #define SWELTER_UNDEF_NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
        #define SWELTER_UNDEF_WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #ifdef SWELTER_UNDEF_NOMINMAX
        #undef NOMINMAX
        #undef SWELTER_UNDEF_NOMINMAX
    #endif
    #ifdef SWELTER_UNDEF_WIN32_LEAN_AND_MEAN
        #undef WIN32_LEAN_AND_MEAN
        #undef SWELTER_UNDEF_WIN32_LEAN_AND_MEAN
    #endif
    #include <cstddef>
    #include <vector>
#elif defined(__linux__)
    #include <charconv>
    #include <fstream>
    #include <set>
    #include <string>
    #include <string_view>
    #include <utility>
#elif defined(__APPLE__)
    #include <sys/sysctl.h>
#endif

namespace Swelter
{
    namespace System
    {
        namespace detail
        {
            /**
             * @brief Asks the operating system for the number of physical cores.
             * @return The number of physical cores, or 0 if it can't be known on this platform or
             *         the query fails. getPhysicalCores() decides what to do then.
             */
            #if defined(_WIN32)
                inline std::uint32_t queryPhysicalCores()
                {
                    // First call: only asks for the size of the buffer.
                    DWORD len = 0;
                    if(GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len) ||
                       GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0)
                    {
                        return 0;
                    }

                    std::vector<std::byte> buffer(len);
                    if(!GetLogicalProcessorInformationEx(RelationProcessorCore,
                            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &len))
                    {
                        return 0;
                    }

                    // One entry of variable size per physical core.
                    std::uint32_t cores = 0;
                    for(DWORD offset = 0; offset < len; )
                    {
                        const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + offset);
                        if(info->Relationship == RelationProcessorCore)
                        {
                            ++cores;
                        }
                        offset += info->Size;
                    }
                    return cores;
                }

            #elif defined(__linux__)
                /**
                 * @brief Reads the number after the ':' of a /proc/cpuinfo line.
                 * @return The number, or -1 if the line has none. Doesn't throw (D-12).
                 */
                inline int cpuinfoValue(std::string_view line)
                {
                    const std::size_t colon = line.find(':');
                    if(colon == std::string_view::npos)
                    {
                        return -1;
                    }

                    std::string_view value = line.substr(colon + 1);
                    while(!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                    {
                        value.remove_prefix(1);
                    }

                    int number = -1;
                    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
                    return ec == std::errc{} ? number : -1;
                }

                inline std::uint32_t queryPhysicalCores()
                {
                    // Each logical CPU has a "physical id" (socket) and a "core id" (core inside the
                    // socket). Hyper-threads share both, so the distinct pairs are the physical cores.
                    // Some systems (ARM, many virtual machines) don't have these fields: then it returns 0.
                    std::ifstream cpuinfo("/proc/cpuinfo");
                    std::string line;
                    std::set<std::pair<int, int>> cores;

                    int physical_id = -1;
                    int core_id = -1;

                    while(std::getline(cpuinfo, line))
                    {
                        if(line.starts_with("physical id"))
                        {
                            physical_id = cpuinfoValue(line);
                        }
                        else if(line.starts_with("core id"))
                        {
                            core_id = cpuinfoValue(line);
                        }

                        if(physical_id != -1 && core_id != -1)
                        {
                            cores.insert({physical_id, core_id});
                            physical_id = -1;
                            core_id = -1;
                        }
                    }
                    return static_cast<std::uint32_t>(cores.size());
                }

            #elif defined(__APPLE__)
                inline std::uint32_t queryPhysicalCores()
                {
                    int cores = 0;
                    std::size_t size = sizeof(cores);
                    if(sysctlbyname("hw.physicalcpu", &cores, &size, nullptr, 0) == 0 && cores > 0)
                    {
                        return static_cast<std::uint32_t>(cores);
                    }
                    return 0;
                }

            #else
                inline std::uint32_t queryPhysicalCores()
                {
                    return 0;       // Unknown platform: getPhysicalCores() falls back to the logical cores.
                }
            #endif
        } // namespace detail

        /**
         * @brief Number of physical cores of the machine.
         *
         * Asks the operating system (Windows, Linux and macOS). If the platform isn't supported or the
         * query fails, it falls back to std::thread::hardware_concurrency(), which counts logical cores
         * (two per core with Hyper-Threading). If that is 0 too, it returns 1 (D-15).
         * @return The number of cores, always at least 1.
         */
        inline std::uint32_t getPhysicalCores()
        {
            if(const std::uint32_t cores = detail::queryPhysicalCores(); cores != 0)
            {
                return cores;
            }

            const unsigned logical = std::thread::hardware_concurrency();
            return logical != 0 ? static_cast<std::uint32_t>(logical) : 1U;
        }
    } // namespace System
} // namespace Swelter

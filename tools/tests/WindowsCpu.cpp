// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>

// FILETIME durations are in 100 ns ticks. Use user + kernel time, excluding
// time spent waiting for the scheduler, just like the POSIX thread clock.
double windowsCpuSeconds (bool currentThread)
{
    FILETIME created {}, exited {}, kernel {}, user {};
    const auto ok = currentThread ? GetThreadTimes (GetCurrentThread(), &created, &exited, &kernel, &user)
                                  : GetProcessTimes (GetCurrentProcess(), &created, &exited, &kernel, &user);
    if (! ok)
        return 0.0;
    const auto ticks = [] (FILETIME t) { return (std::uint64_t (t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double> (ticks (kernel) + ticks (user)) / 1.0e7;
}

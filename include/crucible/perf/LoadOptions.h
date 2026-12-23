#pragma once

// The options of a load of a facade of the perf layer: the lines that the
// load reports on stderr, and the sample periods of the PMU events.  The
// entry of a program gives them, such as the vessel from the environment of
// Python, and a test or a bench in its code.  The perf layer reads no
// environment.  A load that takes the default options reports each facade
// that does not come up, and samples each PMU event at the period of the
// event.

#include <fixy/Core.h>
#include <foundation/core/NonZeroCount.h>

#include <cstdint>

namespace crucible::perf {

// The lines that a load reports on stderr.
enum class LoadReports : std::uint8_t {
    // No line.
    none = 0,
    // The lines of each facade that does not come up, and a line for each
    // facade whose programs attach only in part.
    failures = 1,
    // The lines of failures, a line for each program that does not attach,
    // and the log of the verifier for a program that it refuses.
    each_step = 2,
};

// The sample periods of the PMU events of the facade PmuSample.  A period is
// the count of the events between two samples.  No value takes the period of
// the event (fixy/os/PerfEvent.h and src/perf/PmuSample.cpp).
struct PmuPeriods {
    // The cache, branch and TLB events.
    ::fixy::Option<::foundation::core::NonZeroCount> hardware{};
    // The two events of the dynamic AMD PMU.
    ::fixy::Option<::foundation::core::NonZeroCount> dynamic{};
    // The software events.
    ::fixy::Option<::foundation::core::NonZeroCount> software{};
};

// The options of one load.
struct LoadOptions {
    LoadReports reports = LoadReports::failures;
    std::uint8_t pad_after_reports = 0;
    std::uint16_t pad_before_wide = 0;
    std::uint32_t pad_before_periods = 0;
    PmuPeriods pmu_periods{};
};

// The options of a load that reports no line, such as the load of a test
// that runs on a host with no CAP_BPF.
inline constexpr LoadOptions kQuietLoad{.reports = LoadReports::none};

}  // namespace crucible::perf

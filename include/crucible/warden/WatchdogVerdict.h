#pragma once

// The verdict of the deadline watchdog (crucible/warden/DeadlineWatchdog.h).
//
// The runtime hub stores and returns a verdict, and it names no member of
// the watchdog, so the verdict has a header of its own.

#include <fixy/Core.h>

#include <cstdint>

namespace crucible::warden {

// InsufficientData carries no information. A caller must not read it
// as "healthy" and must not act on it.
enum class WatchdogVerdict : uint8_t {
    InsufficientData = 0,  // nothing to observe, or the observed time proves neither verdict
    Healthy = 1,  // each window of the observed time is within the budget
    Downgrade = 2,  // a window of the observed time is over the budget, and a weaker class is advised
};

[[nodiscard, gnu::pure]] constexpr ::fixy::TextView watchdog_verdict_name(WatchdogVerdict v) noexcept {
    switch (v) {
        case WatchdogVerdict::InsufficientData:
            return "InsufficientData";
        case WatchdogVerdict::Healthy:
            return "Healthy";
        case WatchdogVerdict::Downgrade:
            return "Downgrade";
        default:
            return "Invalid";
    }
}

}  // namespace crucible::warden

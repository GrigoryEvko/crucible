// A caller gives the watchdog a copy of the cell of the recording claim.  The recorder
// writes only its own cell, so the copy would miss a release that comes during a count.
// The cell does not copy.
#include <crucible/warden/RecordingClaim.h>

int main() {
    ::crucible::warden::RecordingClaimCell const recorder{};
    auto const observe = [copy = recorder]() noexcept { return copy.read(); };
    return observe().is_none() ? 0 : 1;
}

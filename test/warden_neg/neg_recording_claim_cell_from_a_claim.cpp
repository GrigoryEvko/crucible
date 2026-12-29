// A caller reads the claim one time and gives the watchdog a cell with that claim.  The
// second read of the watchdog would then give the same claim after a release too.  No cell
// starts from a claim.
#include <crucible/warden/RecordingClaim.h>

int main() {
    ::crucible::warden::RecordingClaimCell const recorder{};
    ::crucible::warden::RecordingClaimCell const frozen{recorder.read()};
    return frozen.read().is_none() ? 0 : 1;
}

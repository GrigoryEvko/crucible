// A body gives a named ViewMut to the scan in place.  The scan would write
// the run while the name stays with the body, so the run would have two
// writers.  The scan in place takes the ViewMut by move.

#include <foundation/core/Keyed.h>
#include <foundation/core/Scan.h>

int main() {
    // A local holder of four floats, with the fresh brand of this call.
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<float, 4>);
    storage.with_mut([](auto run) noexcept { ::foundation::core::scan_exclusive_sums_in_place(run); });
    return 0;
}

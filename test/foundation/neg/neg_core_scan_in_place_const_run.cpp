// A body gives a const ViewMut to the scan in place, with the std::move that
// the refusal of a named ViewMut asks for.  A const ViewMut writes nothing, so
// it gives the scan no writer of the run.

#include <foundation/core/Keyed.h>
#include <foundation/core/Scan.h>

#include <utility>

int main() {
    // A local holder of four floats, with the fresh brand of this call.
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<float, 4>);
    storage.with_mut([](auto run) noexcept {
        auto const& shared = run;
        ::foundation::core::scan_exclusive_sums_in_place(std::move(shared));
    });
    return 0;
}

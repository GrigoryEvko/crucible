// A body of the frame door with_mut of a keyed holder of a FixedArray gives a
// value that names the brand of its frame.  The value holds no address, but a
// brand outside its frame would prove a fact about a frame that has ended.
// The result of a frame door names no brand of the frame.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace {

template <class Brand>
struct Proof final {};

}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    auto proof = holder.with_mut([](auto run) noexcept { return Proof<typename decltype(run)::brand_type>{}; });
    static_cast<void>(proof);
    return 0;
}

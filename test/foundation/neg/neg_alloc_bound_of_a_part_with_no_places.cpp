// Negative compile test.  This file must fail to compile.
//
// The part states its facts, but it leaves its places at zero, which says that no number
// bounds them.  So it does not satisfy StatesPlaces, and no fold takes it into a sum.

#include <foundation/alloc/Demand.h>
#include <foundation/alloc/PlaceFacts.h>

namespace {
struct Endless final {
    using value_type = int;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.when_full = ::foundation::alloc::FullAnswer::grows};
    }
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::PartBound bound = ::foundation::alloc::bound_part<Endless>();
    return bound.contents.raw() == 0 ? 0 : 1;
}

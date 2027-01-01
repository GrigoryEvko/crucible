// Negative compile test.  This file must fail to compile.
//
// The caller gives a limit, and the contents of the part name none.  So the limit bounds none of
// their blocks, and a bound that took no notice of it would hide that.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace {
namespace core = ::foundation::core;
struct RowLimit {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
};
struct Shelf final {
    using value_type = core::Box<int>;
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = core::ElementCount{std::size_t{8}}};
    }
    core::Option<core::Box<int>> kept;
};
}  // namespace

int main() {
    using ::foundation::alloc::EmptyHand;
    constexpr ::foundation::alloc::PartBound bound =
        ::foundation::alloc::bound_part<Shelf, EmptyHand, EmptyHand, ::foundation::alloc::SharedLimit<RowLimit>>();
    return bound.contents.raw() == 0 ? 0 : 1;
}

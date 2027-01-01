// Negative compile test.  This file must fail to compile.
//
// The contents of the part name a limit on the rows of all contents together.  The caller gives a
// limit that the contents do not name, so nothing in the pipeline counts their rows.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <cstdint>

namespace {
namespace core = ::foundation::core;
struct RowLimit {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
};
struct OtherLimit {
    static constexpr core::ElementCount most_rows{std::size_t{1000}};
};
struct Rowed final {
    using shares_limit_of = RowLimit;
    [[nodiscard]] static consteval core::ByteCount most_shared_heap_bytes(core::ElementCount rows,
                                                                          core::ElementCount /*contents*/) noexcept {
        return core::ByteCount{8 * rows.raw()};
    }
    core::HeapArray<std::uint64_t> values;
};
struct Shelf final {
    using value_type = core::Box<Rowed>;
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = core::ElementCount{std::size_t{8}}};
    }
};
}  // namespace

int main() {
    using ::foundation::alloc::EmptyHand;
    constexpr ::foundation::alloc::PartBound bound =
        ::foundation::alloc::bound_part<Shelf, EmptyHand, EmptyHand, ::foundation::alloc::SharedLimit<OtherLimit>>();
    return bound.contents.raw() == 0 ? 0 : 1;
}

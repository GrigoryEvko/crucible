// The value of a combine borrows no part of an operand.
//
// Violation: each value keeps a Ref of its left operand.  The left operand of a later combine is a
// partial value of the tree, which is an object of the door, so the last value would name a frame
// that ended.
//
// Expected diagnostic: no reduce_by_tree takes the combine, because the gate BorrowsNoPart of the
// concept TreeCombine refuses the value.

#include <foundation/core/Array.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace {
namespace core = ::foundation::core;

struct Part final {
    core::Option<core::Ref<Part const>> left{};
    std::uint64_t sum = 0;
};
}  // namespace

int main() {
    core::FixedArray<Part, 7> const parts{};
    auto const whole = core::reduce_by_tree(parts.view(), [](Part const& left, Part const& right) noexcept {
        return Part{.left = core::some(core::erase_brand(core::to(left))), .sum = left.sum + right.sum};
    });
    return whole.is_some() ? 0 : 1;
}

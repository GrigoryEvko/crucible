// The combine of a reduction by a tree owns a memory with a mutable View.  Its call is
// const, and it still can store a View of its own local in the memory, which the call for
// the next pair reads.  The store twin of the door refuses it (RepeatGates of
// foundation/core/DoorGates.h).

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>

namespace {
struct Memory {
    mutable ::foundation::core::View<int const> kept{};
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    ::foundation::core::Option<int> const total = ::foundation::core::reduce_by_tree(
        values.view(), [memory = Memory{}](int const& left, int const& right) noexcept {
            memory.kept = ::foundation::core::View<int const>{};
            return left + right;
        });
    return total.is_some() ? 0 : 1;
}

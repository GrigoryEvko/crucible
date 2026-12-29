// The function of map of a walk owns a memory with a mutable View.  Its call is const,
// and it still can store a View of its own local in the memory, which the call for the
// next element reads.  The store twin of the adapter refuses it (RepeatGates of
// foundation/core/DoorGates.h).

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/core/Walk.h>

namespace {
struct Memory {
    mutable ::foundation::core::View<int const> kept{};
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    return values.view()
        .walk()
        .map([memory = Memory{}](int const& value) noexcept {
            memory.kept = ::foundation::core::View<int const>{};
            return value;
        })
        .fold(0, [](int sum, int value) noexcept { return sum + value; });
}

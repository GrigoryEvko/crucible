// A door makes its body the owner of an rvalue argument that can keep a borrow, so the
// argument moves with no throw.
//
// Violation: the argument is a temporary that holds a View, and its move can throw.
// The body takes it by an rvalue reference.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h, and it asks for a move that throws nothing.

#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};

    Holder() noexcept = default;
    Holder(Holder&& other) noexcept(false) : note{other.note} {}
};
}  // namespace

int main() {
    auto const box = ::foundation::core::mint_box<int>(::foundation::effects::testing::test().alloc, 3);
    ::foundation::core::with_view(box, [](int const&, Holder&&) noexcept {}, Holder{});
    return 0;
}

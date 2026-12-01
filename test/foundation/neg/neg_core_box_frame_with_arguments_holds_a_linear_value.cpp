// The body of the frame door of a Box with arguments captures a linear end by
// move.  The door calls the body with no consume, so the end would end with
// the body.  A token of the caller goes to the body as an argument, not as a
// capture.  The linear twin of the door (LinearBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <foundation/Linear.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace

int main() {
    fc::Box<int> box = fc::mint_box<int>(::foundation::effects::testing::test().alloc, 41);
    End end{7};
    static_cast<void>(fc::with_mut(
        std::move(box), [held = std::move(end)](int& object, int added) noexcept { object += added + held.handle; },
        1));
    return 0;
}

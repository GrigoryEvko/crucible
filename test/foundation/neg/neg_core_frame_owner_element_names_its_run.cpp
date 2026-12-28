// A class of the base holds one element in place, and the element holds the
// View of a run of its own type.  The class states the friend lend_frame_run_
// as a HeapArray does, and lends the run that the View of its element names,
// a run that another object owns.  The test of the owner reads the element as
// a part of the run, but an element that reaches its own type through a
// borrow fails it, so the free frame door refuses the class (OwnsLentRun of
// foundation/core/Array.h), and the refused twin of with_mut gives the reason.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[chain](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::frame_owner_probe {
struct Chain {
    View<Chain> rest{};
};

class ChainOwner final {
    Chain head_{};

public:
    using element_type = Chain;

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, ChainOwner& owner,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(owner.head_.rest);
    }
};
}  // namespace foundation::core::frame_owner_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

int main() {
    core::frame_owner_probe::ChainOwner owner{};
    core::with_mut(std::move(owner), [](auto run) noexcept { static_cast<void>(run.size()); });
    return 0;
}

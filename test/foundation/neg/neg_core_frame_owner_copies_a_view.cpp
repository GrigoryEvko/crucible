// A class of the base holds the View of a run, keeps its default copy, and
// states the friend lend_frame_run_ as a HeapArray does.  A copy of it names
// the same run, so two frames of two copies would give one run two brands.
// The free frame door takes only an owner that owns its run alone
// (OwnsLentRun of foundation/core/Array.h), so the refused twin of with_mut
// gives the reason.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[shared-run](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::frame_owner_probe {
template <class T>
class SharedRun final {
    View<T> run_;

public:
    using element_type = T;

    explicit SharedRun(View<T> run) noexcept : run_{run} {}

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, SharedRun& owner,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(owner.run_);
    }
};
}  // namespace foundation::core::frame_owner_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

int main() {
    core::frame_owner_probe::SharedRun<int> owner{core::View<int>{}};
    core::with_mut(std::move(owner), [](auto run) noexcept { static_cast<void>(run.size()); });
    return 0;
}

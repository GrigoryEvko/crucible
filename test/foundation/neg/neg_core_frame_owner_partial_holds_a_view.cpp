// A class template of the base holds one element in place, and its partial
// specialization for a View element holds the View of a run of Views that
// another object owns.  Each states the friend lend_frame_run_ as a HeapArray
// does, and the specialization lends that foreign run.  The test of the
// owner reads the class of the specialization itself, so the free frame door
// refuses it (OwnsLentRun of foundation/core/Array.h), and the refused twin
// of with_mut gives the reason.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[part-owner](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::frame_owner_probe {
template <class T>
class PartOwner final {
    T slot_{};

public:
    using element_type = T;

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, PartOwner& /*owner*/,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(View<T>{});
    }
};

template <class U>
class PartOwner<View<U>> final {
    View<View<U>> foreign_;

public:
    using element_type = View<U>;

    explicit PartOwner(View<View<U>> foreign) noexcept : foreign_{foreign} {}

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, PartOwner& owner,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(owner.foreign_);
    }
};
}  // namespace foundation::core::frame_owner_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

int main() {
    core::frame_owner_probe::PartOwner<core::View<int const>> owner{core::View<core::View<int const>>{}};
    core::with_mut(std::move(owner), [](auto run) noexcept { static_cast<void>(run.size()); });
    return 0;
}

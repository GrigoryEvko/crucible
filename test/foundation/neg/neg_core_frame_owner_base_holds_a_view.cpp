// A class template of the base states the friend lend_frame_run_ as a
// HeapArray does, and holds its slot in a base.  The base has a partial
// specialization for a View element, which holds the View of a run of Views
// that another object owns.  The owner has one definition for each element,
// but the test of the owner reads its base as the class states it, so the
// free frame door refuses it (OwnsLentRun of foundation/core/Array.h), and the
// refused twin of with_mut gives the reason.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[slot-base](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::frame_owner_probe {
template <class T>
struct SlotBase {
    T slot_{};
};

template <class U>
struct SlotBase<View<U>> {
    View<View<U>> foreign_{};
};

template <class T>
class BasedOwner final : public SlotBase<T> {
public:
    using element_type = T;

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, BasedOwner& /*owner*/,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(View<T>{});
    }
};
}  // namespace foundation::core::frame_owner_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

int main() {
    core::frame_owner_probe::BasedOwner<core::View<int const>> owner{};
    core::with_mut(std::move(owner), [](auto run) noexcept { static_cast<void>(run.size()); });
    return 0;
}

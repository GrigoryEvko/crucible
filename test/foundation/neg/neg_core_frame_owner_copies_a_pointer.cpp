// A class of the base holds the address of its first element and a count,
// keeps its default copy, and states the friend lend_frame_run_ as a HeapArray
// does.  A copy of it names the same storage, so two frames of two copies
// would give one run two brands.  The free frame door takes only an owner that
// owns its run alone (OwnsLentRun of foundation/core/Array.h), so the refused
// twin of with_mut gives the reason.  The lend gives an empty run, because the
// door refuses the class before it reads the run.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[shared-words](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::frame_owner_probe {
template <class T>
class SharedWords final {
    T* first_ = nullptr;
    std::size_t count_ = 0;

public:
    using element_type = T;

    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, SharedWords& /*owner*/,
                                                    Lend&& lend) noexcept {
        return static_cast<Lend&&>(lend)(View<T>{});
    }
};
}  // namespace foundation::core::frame_owner_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

int main() {
    core::frame_owner_probe::SharedWords<int> owner{};
    core::with_mut(std::move(owner), [](auto run) noexcept { static_cast<void>(run.size()); });
    return 0;
}

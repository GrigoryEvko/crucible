// A frame door lends no element that can keep a borrow of a local of the body.
//
// Violation: the element of the list holds a View.  The body has no capture, and
// it writes a View of its own array into the element.  The array ends with the
// body, and the list goes back to the caller with the View.
//
// Expected diagnostic: the twin of the gates names LentElement of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::FixedList<Holder, 1> list{};
    static_cast<void>(list.append(Holder{}));
    auto const back = ::foundation::core::with_mut(std::move(list), [](auto run) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        for (Holder& held : run)
            held.note = local.view();
    });
    return static_cast<int>(back.size());
}

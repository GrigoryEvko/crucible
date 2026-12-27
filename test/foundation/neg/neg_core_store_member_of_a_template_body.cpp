// The body of the frame door with_view of a SmallList is a named object of a
// specialization of a class template, and it keeps the View of the frame in a
// member.  A specialization has no identifier, as a closure has none, but the
// caller reads its member after the call.  The store check of the door
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h) reads it as a named
// class, so the store twin of the door refuses the body with its reason.

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/SmallList.h>

#include <cstddef>

namespace {

template <class T>
struct Keeper {
    ::foundation::core::Option<::foundation::core::View<T const>> kept{::foundation::core::none};
    void operator()(::foundation::core::View<T const> elements) noexcept { kept = ::foundation::core::some(elements); }
};

}  // namespace

int main() {
    auto list = ::foundation::core::mint_small_list<int, 2>(
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::size_t>{64});
    Keeper<int> keeper{};
    list.with_view(keeper);
    return keeper.kept.is_some() ? 0 : 1;
}

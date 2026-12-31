// A result of the frame door of a list can borrow an object of the process, which
// ref_of_static proves.  The object below is a static local behind a function.  Its Ref
// from to() has a fresh brand, which tells nothing about the end of the object, so the
// door refuses the body.

#include <foundation/core/List.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] int const& held_limit() noexcept {
    static int const limit = 5;
    return limit;
}

}  // namespace

int main() {
    auto [kept, back] = fc::with_mut(fc::FixedList<int, 2>{}, [](auto) noexcept { return fc::to(held_limit()); });
    static_cast<void>(back);
    return *kept;
}

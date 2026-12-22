// A door calls a body through call_lent_with_made, and the body gives a reference into the
// value that the maker built.  That value ends with the call, so the reference would name
// an ended object.  The constraint of the door refuses each result that is a reference.
#include <foundation/Linear.h>

namespace {
struct Seated {
    int place = 0;
    constexpr explicit Seated(int value) noexcept : place{value} {}
    Seated(Seated const&) = delete("a seated value of the fixture has no copy and no move");
};
struct PlaceOf {
    constexpr int const& operator()(int /*left*/, Seated const& seated) const noexcept { return seated.place; }
};
}  // namespace

int main() {
    return ::foundation::linear::call_lent_with_made(PlaceOf{}, 1, []() noexcept -> Seated { return Seated{2}; });
}

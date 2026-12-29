// The predicate of find_if holds a View, and its two call templates take their own object.
// One of them names the class in its constraint, and the other one names the const class.
// So the predicate runs the first one as it is, and a const object of it runs the second
// one.  No question of a door tells which of two templates runs, so the scan refuses the
// predicate and runs neither of them (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <concepts>

struct NamesItsOwnClass {
    ::foundation::core::View<int const> seen{};

    template <class Self>
        requires std::same_as<Self, NamesItsOwnClass>
    bool operator()(this Self& self, int const& value) noexcept {
        return self.seen.size() == 0 && value == 2;
    }
    template <class Self>
        requires std::same_as<Self, NamesItsOwnClass const>
    bool operator()(this Self& /*self*/, int const& value) noexcept {
        return value == 3;
    }
};

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    auto const found = ::foundation::core::find_if(values.view(), NamesItsOwnClass{});
    return static_cast<int>(found.is_some());
}

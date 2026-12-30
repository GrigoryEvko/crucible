// A class nests in a class template, and its member holds the scope brand of the
// template.  The name of the nested class shows no template argument, so no gate
// reads the brand in its type.  The read of the parts of the class
// (foundation/core/TypeParts.h) stops the build, and the error names the cure: a
// class template beside the outer one, which takes the outer class as its argument.
//
// The class SeatOf below is that cure, and HoldsNoBorrow reads it with no error.

#include <foundation/Brand.h>
#include <foundation/core/Choice.h>

template <class Brand>
struct Stamp {
    int value = 0;
};

template <class Latch>
struct SeatOf {
    typename Latch::stamp_type stamp{};
};

template <class Brand>
struct Latch {
    using stamp_type = Stamp<Brand>;
    struct Seat {
        Stamp<Brand> stamp{};
    };
};

using Brand = CRUCIBLE_SCOPE_BRAND;

// The read of the cure gives an answer.
inline constexpr bool cure_holds_no_borrow = ::foundation::core::HoldsNoBorrow<SeatOf<Latch<Brand>>>;

int main() { return cure_holds_no_borrow && ::foundation::core::HoldsNoBorrow<Latch<Brand>::Seat> ? 1 : 0; }

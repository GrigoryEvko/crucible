// The compile-time checks of foundation/MemberOrder.h.

#include <foundation/MemberOrder.h>

namespace foundation::detail::member_order_checks {

struct Lender {
    int value = 0;
};

struct Borrower {
    int const* lent = nullptr;
};

// A holder whose lender comes first, so its borrower ends first.
struct InOrder {
    Lender lender{};
    [[no_unique_address]] Lender shadow{};
    Borrower borrower{};
};

// A holder whose borrower comes first, so it would end after its lender.
struct OutOfOrder {
    Borrower borrower{};
    Lender lender{};
};

// A second class with members of the same names.
struct Other {
    Lender lender{};
    Borrower borrower{};
};

static_assert(lends_before<^^InOrder::lender, ^^InOrder::borrower>());
static_assert(lends_before<^^InOrder::shadow, ^^InOrder::borrower>());
static_assert(!lends_before<^^InOrder::borrower, ^^InOrder::lender>());
static_assert(!lends_before<^^OutOfOrder::lender, ^^OutOfOrder::borrower>());
// One member does not lend to itself.
static_assert(!lends_before<^^InOrder::lender, ^^InOrder::lender>());
// Members of two classes have no order.
static_assert(!lends_before<^^Other::lender, ^^InOrder::borrower>());
// A type is no member.
static_assert(!lends_before<^^Lender, ^^InOrder::borrower>());

}  // namespace foundation::detail::member_order_checks

// The compile-time checks of foundation/MemberOrder.h.

#include <foundation/MemberOrder.h>

namespace foundation::detail::member_order_checks {

struct Lender {
    int value = 0;
};

struct Borrower {
    int lent_position = 0;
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

// A class states the order of its private members inside itself, where the
// access of its own scope reaches them.
class PrivateOrder {
public:
    [[nodiscard]] static consteval bool has_lender_first() {
        return lends_before<^^PrivateOrder::lender_, ^^PrivateOrder::borrower_>();
    }

private:
    Lender lender_{};
    Borrower borrower_{};
};

// A member that the call site cannot reach drops out of both positions, so
// the order of the two public members stays.
class MixedAccess {
public:
    Borrower borrower{};

private:
    Lender hidden_{};

public:
    Lender lender{};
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
static_assert(PrivateOrder::has_lender_first());
static_assert(lends_before<^^MixedAccess::borrower, ^^MixedAccess::lender>());
static_assert(!lends_before<^^MixedAccess::lender, ^^MixedAccess::borrower>());

}  // namespace foundation::detail::member_order_checks

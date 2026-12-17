// Negative compile test.  This file must fail to compile.
//
// A holder states with lends_before that its lender comes before its
// borrower, so the borrower ends first.  Here the borrower is declared
// first, so it would end after its lender, and the statement fails.
//
// Expected diagnostic: the static_assert of the constructor of the holder,
// with its reason.

#include <foundation/MemberOrder.h>

namespace {

struct Lender {
    int value = 0;
};

struct Borrower {
    int lent_position = 0;
};

struct Holder {
    Holder() noexcept {
        static_assert(::foundation::lends_before<^^Holder::lender, ^^Holder::borrower>(),
                      "the borrower of the holder ends after its lender");
    }

    Borrower borrower{};
    Lender lender{};
};

}  // namespace

int main() {
    Holder const holder{};
    return holder.lender.value;
}

// The roster test of the product borrows (test/test_product_borrow_roster.cpp)
// reads each class of the namespace crucible with the walk of
// test/borrow_roster.h.  Each class that holds a borrow needs a row of its
// roster.  The walk fails closed, so a class whose definition the unit cannot see
// needs a row of the form unreadable.
//
// This fixture plants two classes in the namespace crucible, with no row: a
// class that holds a View, and a class that the fixture declares and never
// defines.  A third class holds a View and has its row, so the walk accepts it.
// The build stops with the names of the first two classes.  The fixture reads no
// product header, because the walk is the same for each class of the namespace.

#include "../borrow_roster.h"

#include <fixy/Core.h>

namespace crucible {

struct BorrowRosterProbe {
    ::fixy::View<int const> held{};
};

struct BorrowRosterUnreadProbe;

struct BorrowRosterListed {
    ::fixy::View<int const> held{};
};

}  // namespace crucible

namespace {

constexpr ::fixy::FixedArray<::borrow_roster::RosterRow, 1> kBorrowRoster{
    ::borrow_roster::RosterRow{"crucible::BorrowRosterListed",
                               ::borrow_roster::forms_of(::borrow_roster::BorrowForm::call_value),
                               "The view names a buffer of the caller."},
};

constexpr ::borrow_roster::RosterVerdict kVerdict = ::borrow_roster::judge_roster<kBorrowRoster>(^^::crucible);

static_assert(kVerdict.faults.size() == 0, kVerdict.faults);

}  // namespace

int main() { return 0; }

// The roster test of the product borrows (test/test_product_borrow_roster.cpp)
// reads each class of the namespace crucible.  Each class that holds a borrow
// needs a row of its roster.  The walk fails closed, so a class whose
// definition the unit cannot see needs a row of the form unreadable.
//
// This fixture plants two classes in the namespace crucible, with no row: a
// class that holds a View, and a class that the fixture declares and never
// defines.  The walk reads the members that the unit declares before the walk
// runs, so the fixture plants the two classes first and includes the test
// after them.  The build stops with the names of the two classes.
//
// The include names the test with no `..`, because the compiler looks for such
// a name beside each search directory too.  One of them is in the build, whose
// directories change all the time, and the store then keeps no result
// (assay.loop.fixture.store, item 5).

#include <fixy/Core.h>

namespace crucible {

struct BorrowRosterProbe {
    ::fixy::View<int const> held{};
};

struct BorrowRosterUnreadProbe;

}  // namespace crucible

#include "test_product_borrow_roster.cpp"

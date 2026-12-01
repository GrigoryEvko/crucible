// A FixedArray holds its elements in its own bytes, so a View of it names the
// storage of that object.  A move of the array into a second local copies the
// elements, and the View still names the moved-from source, while each write
// goes to the destination.  The kind stale-borrow of the rule view-escape
// refuses a read of the View after the move.

#include <foundation/core/Array.h>

#include <utility>

namespace fc = ::foundation::core;

using Values = fc::FixedArray<int, 4>;

int main() {
    Values source{};
    source.set(fc::index<0>(), 1);
    fc::View<int const, 4> const kept = source.view();
    Values moved{std::move(source)};
    moved.set(fc::index<0>(), 9);
    return kept.at(fc::index<0>()) + moved.at(fc::index<0>());
}

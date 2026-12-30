// Negative-compile test. This file must fail to compile.
//
// The function takes a View of the numbers in the first element of an array.  Then the
// body of the frame door with_mut gives each element new numbers, and the door gives the
// array back.  The View names the old numbers, which the body ended.
//
// Expected diagnostic: the read uses a borrow of the array after the call of the door.

#include <fixy/Core.h>

#include <cstddef>
#include <utility>

namespace {

using Numbers = ::fixy::HeapArray<int>;
using Table = ::fixy::HeapArray<Numbers>;

[[maybe_unused]] std::size_t read_the_old_numbers(Table table) noexcept {
    ::fixy::View<int const> const view = table.get(0).expect("the table holds a row")->view();
    Table const back = ::fixy::with_mut(std::move(table), [](auto rows) noexcept {
        for (Numbers& numbers : rows)
            numbers = Numbers{};
    });
    return view.size() + back.size();
}

}  // namespace

int main() { return 0; }

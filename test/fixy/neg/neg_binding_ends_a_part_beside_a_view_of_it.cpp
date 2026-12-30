// Negative-compile test. This file must fail to compile.
//
// The function takes a View of the array in the first part of a Record.  Then it gives
// that part a new array through a name of a structured binding by reference, and it reads
// the View.  The name of the binding and the door at() of the Record name one part.
//
// Expected diagnostic: the read uses a borrow of the Record after the assignment ends it.

#include <fixy/Core.h>

#include <cstddef>
#include <utility>

namespace {

using Numbers = ::fixy::HeapArray<int>;

[[maybe_unused]] std::size_t read_the_old_part(::fixy::Record<Numbers, int> record, Numbers next) noexcept {
    auto& [numbers, count] = record;
    ::fixy::View<int const> const view = record.at(::fixy::index<0>()).view();
    numbers = std::move(next);
    ++count;
    return view.size();
}

}  // namespace

int main() { return 0; }

// A Record that a declaration builds holds the borrow of each of its parts.
//
// Violation: a part of the Record is a View of an array.  The program gives the
// array new storage, and it then reads the part, whose storage has ended.
//
// Expected diagnostic: the borrow check names the read and the assignment.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {
[[maybe_unused]] std::size_t read_past_the_owner(::foundation::core::HeapArray<int> items,
                                                 ::foundation::core::HeapArray<int> fresh) noexcept {
    ::foundation::core::Record<int, ::foundation::core::View<int const>> const kept{1, items.view()};
    items = std::move(fresh);
    return kept.at(::foundation::core::index<1>()).size();
}
}  // namespace

int main() { return 0; }

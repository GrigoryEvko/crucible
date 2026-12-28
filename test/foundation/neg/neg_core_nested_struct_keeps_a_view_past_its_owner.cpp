// A plain struct holds the borrow of a member of its member.
//
// Violation: a nested member is a View of an array.  The program gives the array
// new storage, and it then reads the View, whose storage has ended.
//
// Expected diagnostic: the borrow check names the read and the assignment.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {
struct Part {
    ::foundation::core::View<int const> run{};
};
struct Holder {
    int count = 0;
    Part part{};
};

[[maybe_unused]] std::size_t read_past_the_owner(::foundation::core::HeapArray<int> items,
                                                 ::foundation::core::HeapArray<int> fresh) noexcept {
    Holder const kept{1, {items.view()}};
    items = std::move(fresh);
    return kept.part.run.size();
}
}  // namespace

int main() { return 0; }

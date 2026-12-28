// A handle that holds a Ref of a list names the list.  So a door of the handle that
// clears the list ends each older View of the storage of an element.
//
// Violation: the body takes such a View through its own Ref parameter, and reads it
// after the door of the handle.
//
// Expected diagnostic: the borrow check names the read and the call.

#include <foundation/core/Array.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
using Items = ::foundation::core::HeapArray<int>;
using Rows = ::foundation::core::FixedList<Items, 4>;
struct RowsBrand final {};
using RowsRef = ::foundation::core::Ref<Rows, RowsBrand>;

struct Handle {
    RowsRef rows;
    void drop_rows() noexcept { rows->clear(); }
};

[[maybe_unused]] std::size_t read_past_the_door(RowsRef rows) noexcept {
    ::foundation::core::View<int const> const old = rows->get(0).expect("the list holds a row")->view();
    Handle handle{rows};
    handle.drop_rows();
    return old.size();
}
}  // namespace

int main() { return 0; }

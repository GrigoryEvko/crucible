#pragma once

// Small values that must not cross to another thread, for the fixtures of the errors and of
// the values of the grains of a pool.  Each one has 4 bytes, copies trivially and has no
// padding, so only its mark tells that it must stay.

#include <foundation/Transfer.h>

#include <cstdint>

namespace thread_token_rig {

// A number that has a meaning only on the thread that made it.
struct[[= ::foundation::transfer::not_sendable{}]] SlotOfThread final {
    std::uint32_t slot = 0;
};

// A number of a resource that belongs to its thread.
struct[[= ::foundation::transfer::thread_bound{}]] BoundSlot final {
    std::uint32_t slot = 0;
};

// A borrow that names a row of a table by its number.
struct Table final {
    int first = 0;
};
template <class Of>
struct[[= ::foundation::transfer::refers{^^Of}]][[= ::foundation::transfer::refers_by_number{}]] RowNumber final {
    std::uint32_t row = 0;
};
using RowOfTable = RowNumber<Table>;

}  // namespace thread_token_rig

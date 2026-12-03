// Negative compile test.  This file must fail to compile.
//
// with_addresses lends the address column of a pool for the time of its call.
// A body that holds the pool by a reference that is not const reaches a
// writer of the columns of the pool, which could give the columns new storage
// while the body holds the column of the old storage.

#include <crucible/PoolAllocator.h>

namespace {

[[maybe_unused]] auto count_through_writer(crucible::PoolAllocator& pool,
                                           crucible::PoolAllocator::InitializedView const& live) {
    return pool.with_addresses(
        live, [&pool](crucible::AddressColumn column) noexcept { return column.size() + pool.num_slots(); });
}

}  // namespace

int main() { return 0; }

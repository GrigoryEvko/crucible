// Negative-compile test. This file must fail to compile.
//
// A class that stores a PoolAllocator::BackedView keeps the proof of a block
// past the scope that made it.  The audit no_scoped_view_field_check walks the
// type of each member, sees the ScopedView behind the alias, and rejects the
// class.  A function that gives the proof of its local pool back is the second
// form of the same escape.

#include <crucible/PoolAllocator.h>

[[maybe_unused]] static auto keep_view_of_local_pool() {
    crucible::PoolAllocator pool;
    return pool.mint_backed_view(::foundation::effects::testing::foreground<crucible::Vigil>());
}

struct OffendingPoolContainer {
    crucible::PoolAllocator::BackedView view_;
};

static_assert(::fixy::no_scoped_view_field_check<OffendingPoolContainer>(),
              "the audit must reject a class that stores a PoolAllocator::BackedView as a field");

int main() { return 0; }

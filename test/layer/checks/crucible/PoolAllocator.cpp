// The compile-time checks of crucible/PoolAllocator.h.

#include <crucible/PoolAllocator.h>
#include <foundation/core/LendTable.h>

namespace crucible {

static_assert(
    sizeof(PoolAllocator) == 88,
    "PoolAllocator layout: the facts (4) and the lends (4) + the block (24) + one HeapColumns of three columns (16 each) + the address "
    "of the first byte (8)");
static_assert(sizeof(PoolBlock) == 24 && sizeof(PoolSlots) == 56);

// A move of a block leaves each byte at its address, so the pair of a pool takes
// it and lends its storage (foundation/core/Paired.h).  The block takes the bytes of
// each of the two alignments of a pool.
static_assert(::foundation::core::PairOwner<PoolBlock> && ::foundation::core::PairDependent<PoolSlots>);
static_assert(::foundation::core::PairOwnerPart<PoolBlock, PoolBlock>
              && ::foundation::core::LendsPairStorage<PoolBlock>);
static_assert(std::is_nothrow_constructible_v<PoolBlock, ::foundation::AlignedBytes<kPoolAlignment>>
              && std::is_nothrow_constructible_v<PoolBlock, ::foundation::AlignedBytes<warden::kHugePageBytes>>);
static_assert(alignof(PoolAllocator) == 8);

// A view must not outlive the scope it was minted in, so storing one in a
// field would let it escape. This walks the struct, nested members included.
static_assert(::fixy::no_scoped_view_field_check<PoolAllocator>());

// The facts of a pool for the count of the slots of its plan.
static_assert(::foundation::alloc::StatesPlacesOfSize<PoolAllocator>
              && !::foundation::alloc::StatesPlaces<PoolAllocator>);
static_assert(PoolAllocator::place_facts_of(::fixy::ElementCount{size_t{9}}).places.raw() == 9);
// A pool with no slot and no byte takes no memory.  The block of a small pool is a whole count of 256
// bytes, and the one of a large pool is a whole count of 2 MiB.
static_assert(PoolAllocator::most_memory_of(::fixy::ElementCount{size_t{0}}, ::fixy::ByteCount{size_t{0}})
              == ::foundation::alloc::MemoryBound{});
static_assert(PoolAllocator::most_memory_of(::fixy::ElementCount{size_t{0}}, ::fixy::ByteCount{size_t{257}}).heap
              == ::foundation::alloc::block_bytes(::fixy::ByteCount{size_t{512}}));
static_assert(
    PoolAllocator::most_memory_of(::fixy::ElementCount{size_t{0}}, ::fixy::ByteCount{(size_t{2} << 20) + 1}).heap.raw()
    == size_t{4} << 20);
static_assert(PoolAllocator::most_memory_of(::fixy::ElementCount{size_t{100}}, ::fixy::ByteCount{size_t{0}}).heap
              == PoolSlotColumns::most_block_bytes(::fixy::ElementCount{size_t{100}}));

// The lend row of the pool (foundation/core/LendTable.h).  The pool gives the
// View of its bytes and of a slot, and the address of a slot, out of a call,
// beside destroy and detach, which free the bytes.  The count of the lends
// refuses a change only while a body door lends the pool, so the row is open,
// and the kind stale-borrow of the plugin holds the route: a read of bytes()
// after destroy() does not compile.  A class of the product states no storage
// mark, because the plugin trusts a mark only in the base, so its step is
// flow_kind.
template <class Pool>
concept GivesPoolBytes = requires(Pool const& pool, typename Pool::BackedView const& backed) { pool.bytes(backed); };
template <class Pool>
concept FreesPoolBytes = requires(Pool& pool) { pool.destroy(); };
static_assert(!::foundation::core::GivesBorrowOut<PoolAllocator> && GivesPoolBytes<PoolAllocator>
              && FreesPoolBytes<PoolAllocator>);
static_assert(::foundation::core::holds_row<PoolAllocator>(::foundation::core::LendClass::gives_out,
                                                           ::foundation::core::StorageMark::bare,
                                                           ::foundation::core::LendStep::flow_kind,
                                                           ::foundation::core::LendRule::open));

}  // namespace crucible

// Negative compile test.  This file must fail to compile.
//
// TransactionLog::commit takes the key of the region in the store that owns
// it.  The key of a store of a different domain is a different type, so a
// log of the keys of one store takes no key of another store.  A lookup of
// such a key in the store would give a value of a different region.
//
// Companion: neg_transaction_region_raw_pointer.cpp refuses a pointer to a
// region.

#include <crucible/Transaction.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

// A valid owner, so the commit is refused for its region argument alone.
class Owner {
public:
    static Owner claim() noexcept { return Owner{}; }
    Owner(const Owner&) = delete;
    ~Owner() {}

private:
    Owner() noexcept {}
};

// The domains of the keys of two stores.
struct StoreRegions final {};
struct OtherRegions final {};

int main() {
    const Owner owner = Owner::claim();
    const auto alloc = ::foundation::effects::testing::test().alloc;
    auto store =
        ::fixy::mint_slot_map<int, StoreRegions>(alloc, ::fixy::Quantity<::fixy::unit::Element, std::uint32_t>{2});
    auto other =
        ::fixy::mint_slot_map<int, OtherRegions>(alloc, ::fixy::Quantity<::fixy::unit::Element, std::uint32_t>{2});
    using StoreKey = decltype(store)::key_type;
    crucible::TransactionLog<16, Owner, StoreKey> log{};
    auto draft = log.begin_tx(owner, ::fixy::session::StepId{1});
    auto const key = other.insert(1).expect("the map has a free slot");
    (void)log.commit(owner, std::move(draft), key, crucible::ContentHash{}, crucible::MerkleHash{1});
    return static_cast<int>(store.size());
}

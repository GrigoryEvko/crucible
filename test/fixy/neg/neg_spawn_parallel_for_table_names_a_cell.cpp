// Negative compile test.  This file must fail to compile.
//
// Each element owns a table on the heap.  The table is right, but each of its rows names
// the one word of the caller, and shard 0 can wait there for shard 1.  The gate reads the
// rows of an owner, and not the address of its storage.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

struct Table {
    ::fixy::HeapArray<waits::Named> const rows;
};

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    auto tables = ::fixy::mint_heap_array_with<Table>(
        waits::rig::eff::testing::test().alloc, ::fixy::HeapCount<Table>::constant<2>(),
        [&word](std::size_t) noexcept { return Table{.rows = waits::make_named<waits::Named>(word)}; });
    auto const wait = [](auto shard, auto place) noexcept {
        for (Table& table : shard)
            waits::wait_or_signal(place.index().raw() == 0, (*table.rows.begin()).word->raised);
    };
    auto const run_loop = [&host, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(std::move(tables), run_loop));
    return 0;
}

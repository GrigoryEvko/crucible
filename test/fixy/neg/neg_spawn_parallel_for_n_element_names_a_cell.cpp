// Negative compile test.  This file must fail to compile.
//
// Each shard writes its own elements, but each element names the one word of the caller.
// So shard 0 can wait there for shard 1.  The gate reads the borrows of the elements that
// a shard writes.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    auto elements = ::fixy::mint_heap_array_with<waits::Named>(
        waits::rig::eff::testing::test().alloc, ::fixy::HeapCount<waits::Named>::constant<2>(),
        [&word](std::size_t) noexcept { return waits::Named{waits::core::to(word)}; });
    static_cast<void>(::fixy::with_region<waits::rig::Written>(std::move(elements), [&host](auto region) noexcept {
        auto const wait = [](auto shard, auto spot) noexcept {
            for (waits::Named& element : shard)
                waits::wait_or_signal(spot.index() == 0, element.word->raised);
        };
        return ::fixy::spawn::mint_parallel_for_n(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                  waits::kBudget, std::move(region), ::fixy::spawn::ShardCount{2},
                                                  ::fixy::spawn::reads(), wait);
    }));
    return 0;
}

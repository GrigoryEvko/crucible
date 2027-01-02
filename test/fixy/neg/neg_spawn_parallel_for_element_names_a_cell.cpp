// Negative compile test.  This file must fail to compile.
//
// Each element that a shard writes holds a name of static storage and a cell of its own,
// and both are right.  It also names the one word of the caller, and shard 0 can wait there
// for shard 1.  The gate asks where each borrow leads.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

#include <foundation/core/StaticText.h>

namespace waits = sibling_wait_rig;

struct Status {
    waits::core::StaticText name;
    waits::Word state{0};
    waits::core::Ref<waits::NamedWord, waits::WordBrand> const word;
};

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    auto elements = ::fixy::mint_heap_array_with<Status>(
        waits::rig::eff::testing::test().alloc, ::fixy::HeapCount<Status>::constant<2>(),
        [&word](std::size_t) noexcept {
            return Status{.name = waits::core::StaticText{"a stage"}, .word = waits::core::to(word)};
        });
    auto const wait = [](auto shard, auto place) noexcept {
        for (Status& element : shard)
            waits::wait_or_signal(place.index().raw() == 0, element.word->raised);
    };
    auto const run_loop = [&host, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(std::move(elements), run_loop));
    return 0;
}

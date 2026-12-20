// The door file of foundation/os/WaitEngine.h: the counts of the signs of a
// lost core of the spins with no park (counts of the signs of the header).
// The file includes no system header.

#include <foundation/os/WaitEngine.h>

#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The shards of the counts.  A thread slot maps to the shard of its index
// modulo the shards, so the threads of the low 64 slots each write a line of
// their own.
inline constexpr std::size_t kSpinSignShards = 64;

// One shard: one count for each kind of SpinSite, on one cache line.
struct alignas(64) SpinSignShard {
    ::foundation::core::FixedArray<::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter>,
                                   kSpinSiteCount>
        signs{};
};

// The counts of the process (counts of the signs of the header).  It is one
// table for the process (CRUCIBLE_PROCESS_WIDE), also when two shared
// libraries hold this file.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::FixedArray<SpinSignShard, kSpinSignShards>
    spin_sign_shards{};

}  // namespace detail

namespace {

using ShardIndex = ::foundation::core::Index<detail::kSpinSignShards>;
using SiteIndex = ::foundation::core::Index<kSpinSiteCount>;

// The shard of the calling thread: the shard of its thread slot, or shard 0
// before its slot claim.  The read claims no slot, because a spin of the
// claim of a slot, such as the fork sweep, counts its signs too.
[[nodiscard]] ShardIndex shard_of_calling_thread() noexcept {
    ::foundation::detail::SlotBlock const* const block = ::foundation::detail::thread_slot_block;
    if (block == nullptr) return ShardIndex::mask(0);
    return ShardIndex::mask(::foundation::detail::ThreadSlotDoor::slot_of(block).raw());
}

// The cell of site in a shard.  Each kind of SpinSite is less than
// kSpinSiteCount (the check file of the header).
[[nodiscard]] SiteIndex index_of(SpinSite site) noexcept { return SiteIndex::mask(static_cast<std::size_t>(site)); }

}  // namespace

void WaitEngine::count_sign_(SpinSite site) noexcept {
    detail::spin_sign_shards.with_element(shard_of_calling_thread(), [site](detail::SpinSignShard& shard) noexcept {
        shard.signs.with_element(
            index_of(site), [](::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter>& count) noexcept {
                static_cast<void>(count.fetch_add_relaxed(1));
            });
    });
}

SpinSigns spin_signs_of(::foundation::core::Nondet /*nondet*/, SpinSite site) noexcept {
    std::uint64_t total = 0;
    for (std::size_t shard = 0; shard < detail::kSpinSignShards; ++shard) {
        total += detail::spin_sign_shards.at(ShardIndex::mask(shard)).signs.at(index_of(site)).load_acquire();
    }
    return SpinSigns{total};
}

}  // namespace foundation::os

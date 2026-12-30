// The door file of foundation/os/WaitEngine.h: the counts of the signs of a
// lost core of the spins with no park (counts of the signs of the header), and
// the sleeps of a doze.  The file includes no system header.

#include <foundation/os/WaitEngine.h>

#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WakeWord.h>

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

bool Doze::begins_a_round_() noexcept {
    if (stage_ == Stage::sleeping) return false;
    // A spin has few rounds, so each one reads the budget again, and the state of the
    // waiter stays small.
    WaitBudget const budget = detail::process_wait_facts.read_default_budget();
    bool has_a_round = false;
    if (stage_ == Stage::spinning) {
        has_a_round = course_.goes_on(budget, EngineCounter::read_());
    } else if (budget.spin_ticks().raw() != 0) {
        course_ = SpinCourse{budget, EngineCounter::read_()};
        has_a_round = true;
    }
    stage_ = has_a_round ? Stage::spinning : Stage::sleeping;
    if (!has_a_round) return false;
    turns_left_ = course_.turns();
    is_long_ = course_.is_long();
    return true;
}

bool Doze::marks_first_(NapWord const& word) noexcept {
    // A partner that took the mark can have stored a cause that the waiter does not wait
    // for.  So the waiter marks the word again before its next nap.
    if (word.is_marked()) return false;
    word.mark();
    turns_left_ = kPausesAfterTheMark;
    is_long_ = false;
    return true;
}

SpinPauses Doze::note_sleep_(Nap nap) noexcept {
    if (sleeps_ != kMostSleeps) ++sleeps_;
    return SpinPauses{nap.microseconds() * 1000 / kDozePauseNanos};
}

SpinPauses Doze::sleep_() noexcept {
    // The first sleep takes 50 microseconds, and five doublings pass the longest one.
    constexpr std::uint32_t kFirstMicroseconds = 50;
    constexpr std::uint32_t kMostDoublings = 5;
    std::uint32_t const doublings = count_sleeps() < kMostDoublings ? count_sleeps() : kMostDoublings;
    std::uint32_t const asked = kFirstMicroseconds << doublings;
    Nap const nap = asked < kLongestDoze.microseconds() ? Nap::of_microseconds(asked) : kLongestDoze;
    // No thread knows the word, so only the time or a signal ends the sleep.
    ::foundation::core::Atomic<std::uint32_t> const own_word{0};
    wait_word_briefly(own_word, 0, nap);
    return note_sleep_(nap);
}

SpinPauses Doze::nap_on_(NapWord const& word) noexcept {
    // Four doublings reach the longest nap.
    constexpr std::uint32_t kMostDoublings = 4;
    std::uint32_t const doublings = count_sleeps() < kMostDoublings ? count_sleeps() : kMostDoublings;
    Nap const nap = Nap::of_microseconds(kLongestDoze.microseconds() << doublings);
    // A partner that took the mark in this moment lets no nap begin, and the waiter reads
    // its condition again.
    if (!word.nap(nap)) return SpinPauses{std::uint32_t{0}};
    return note_sleep_(nap);
}

SpinSigns spin_signs_of(::foundation::core::Nondet /*nondet*/, SpinSite site) noexcept {
    std::uint64_t total = 0;
    for (std::size_t shard = 0; shard < detail::kSpinSignShards; ++shard) {
        total += detail::spin_sign_shards.at(ShardIndex::mask(shard)).signs.at(index_of(site)).load_acquire();
    }
    return SpinSigns{total};
}

}  // namespace foundation::os

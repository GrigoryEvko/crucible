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
    if (stage_ == Stage::sleeping || stage_ == Stage::resting) return false;
    // A spin has few rounds, so each one reads the budget again, and the state of the
    // waiter stays small.
    WaitBudget const budget = detail::process_wait_facts.read_doze_budget();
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

bool Doze::begins_a_round_on_(NapWord const& word) noexcept {
    bool const has_no_spin =
        stage_ == Stage::fresh && !word.guess().should_spin() && !detail::process_wait_facts.has_set_default_spin();
    if (!has_no_spin) return begins_a_round_();
    // The course holds the start of the wait, for the note at its end.
    course_ = SpinCourse{detail::process_wait_facts.read_doze_budget(), EngineCounter::read_()};
    CpuAllowance const allowance = detail::process_wait_facts.read_allowance().value_or(CpuAllowance::each_cpu);
    stage_ = has_nap_for_spin(allowance) ? Stage::resting : Stage::sleeping;
    return false;
}

void Doze::note_cause_(NapWord const& word) const noexcept {
    if (detail::process_wait_facts.has_set_default_spin()) return;
    CauseCame came = CauseCame::inside_the_spin;
    if (stage_ != Stage::spinning) {
        // The wait reads its cause after a wake, which costs about kDefaultSpin.
        std::uint64_t const spin = detail::process_wait_facts.read_doze_budget().spin_ticks().raw();
        std::uint64_t const wake = detail::process_wait_facts.read_stated_budget(kDefaultSpin).spin_ticks().raw();
        if (EngineCounter::read_() - course_.start() > spin + wake) came = CauseCame::after_the_spin;
    }
    word.keep_guess(word.guess().after(came));
}

bool Doze::marks_first_(NapWord const& word) noexcept {
    // A partner that took the mark can have stored a cause that the waiter does not wait
    // for.  So the waiter marks the word again before its next nap.
    if (word.is_marked()) return false;
    word.mark();
    turns_left_ = detail::process_wait_facts.read_doze_budget().check_pauses().raw();
    is_long_ = false;
    return true;
}

SpinPauses Doze::note_end_(Nap nap, NapEnd end, std::int8_t least, std::int8_t most) noexcept {
    if (end == NapEnd::time_passed) {
        if (sleeps_ != kMostSleeps) ++sleeps_;
        if (doublings_ < most) ++doublings_;
        return SpinPauses{nap.microseconds() * 1000 / kDozePauseNanos};
    }
    // A partner that took the mark before the nap gives refused, and the waiter reads its
    // condition again.  It says nothing about the time of the next nap.
    if (end == NapEnd::ended_early && doublings_ > least) --doublings_;
    return SpinPauses{std::uint32_t{0}};
}

SpinPauses Doze::sleep_at_most_(Nap longest) noexcept {
    // The first sleep takes 50 microseconds, and five doublings pass kLongestDoze.
    constexpr std::uint32_t kFirstMicroseconds = 50;
    constexpr std::int8_t kMostDoublings = 5;
    std::uint32_t const asked = kFirstMicroseconds << doublings_;
    Nap const nap = asked < longest.microseconds() ? Nap::of_microseconds(asked) : longest;
    // No thread knows the word, so only the time or a signal ends the sleep.
    ::foundation::core::Atomic<std::uint32_t> own_word{0};
    return note_end_(nap, wait_word_briefly(own_word, 0, nap), 0, kMostDoublings);
}

SpinPauses Doze::nap_on_(NapWord const& word) noexcept {
    if (stage_ == Stage::resting) {
        // This nap says nothing about the time of the next one, so it changes no doublings.
        NapEnd const end = word.nap(kNapForSpin);
        if (end != NapEnd::refused) stage_ = Stage::sleeping;
        return note_end_(kNapForSpin, end, 0, 0);
    }
    // Four doublings of the first nap reach the longest one, and four halvings give 62
    // microseconds.
    constexpr std::int8_t kMostDoublings = 4;
    std::uint32_t const first = kLongestDoze.microseconds();
    Nap const nap = Nap::of_microseconds(doublings_ < 0 ? first >> -doublings_ : first << doublings_);
    return note_end_(nap, word.nap(nap), -kMostDoublings, kMostDoublings);
}

SpinSigns spin_signs_of(::foundation::core::Nondet /*nondet*/, SpinSite site) noexcept {
    std::uint64_t total = 0;
    for (std::size_t shard = 0; shard < detail::kSpinSignShards; ++shard) {
        total += detail::spin_sign_shards.at(ShardIndex::mask(shard)).signs.at(index_of(site)).load_acquire();
    }
    return SpinSigns{total};
}

}  // namespace foundation::os

// The bodies of the purger of the host source (fixy/os/ChunkPurger.h): the
// state of the period and the steps of the purge, which take no context.  The
// gates of the doors stay in the header, and each caller shares one body.
// The file issues no system call: the root gives the pages back.

#include <fixy/os/ChunkPurger.h>

#include <foundation/alloc/Purge.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace fixy::pages {

namespace {

// The rest of the time from the start to now, or zero when it passed.  A reading before the start
// gives the whole time.
[[nodiscard]] ::foundation::os::Nanoseconds rest_of(MonotonicReading const& start, ::foundation::os::Nanoseconds time,
                                                    MonotonicReading const& now) noexcept {
    return now.elapsed_since(start).match(
        [time](::foundation::os::Nanoseconds elapsed) noexcept {
            return elapsed >= time ? ::foundation::os::Nanoseconds{std::uint64_t{0}}
                                   : ::foundation::os::Nanoseconds{time.raw() - elapsed.raw()};
        },
        [time]() noexcept { return time; });
}

// True when the time passed from the start to now.  A reading before the start is not late.
[[nodiscard]] bool has_passed(::foundation::core::Option<MonotonicReading> const& start,
                              ::foundation::os::Nanoseconds time, MonotonicReading const& now) noexcept {
    return start.match(
        [time, &now](MonotonicReading const& from) noexcept {
            return now.elapsed_since(from).match(
                [time](::foundation::os::Nanoseconds elapsed) noexcept { return elapsed >= time; },
                []() noexcept { return false; });
        },
        []() noexcept { return false; });
}

}  // namespace

void detail::free_purger_claim_of_lost_thread_() noexcept {
    PurgerClaimCell& cell = purger_claim_cell;
    std::uint64_t const holder = cell.holder.load_acquire();
    using ::foundation::core::ThreadIdentity;
    ThreadIdentity const caller = ::foundation::core::calling_thread_identity();
    bool const is_mine = cell.used.load_acquire() == holder && cell.user.load_acquire() == caller;
    if (!is_mine) cell.holder.store_release(0);
    if (cell.stepper.load_acquire() != caller) cell.stepper.store_release(ThreadIdentity::no_thread);
}

::foundation::core::Option<::foundation::alloc::PurgeStep> detail::try_step_at_hit_() noexcept {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
    Stepped step{};
    static_cast<void>(Door::try_run_with_([&step](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept {
        step = Stepped::some(Door::purge_(turn, ::foundation::alloc::FlipNews::heaps_too));
    }));
    return step;
}

::foundation::core::Option<::foundation::alloc::PurgeStep>
detail::try_offer_ready_(::foundation::core::ElementCount pages) noexcept {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
    Stepped step{};
    static_cast<void>(Door::try_run_with_([&step, pages](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept {
        step = Stepped::some(Door::offer_ready_(turn, pages));
    }));
    return step;
}

::foundation::core::Option<HostPurgerClaim> detail::PurgerClaimDoor::try_take() noexcept {
    std::uint64_t const number = purger_claim_cell.numbers.fetch_add_acq_rel(1) + 1;
    if (purger_claim_cell.holder.cas_acq_rel(std::uint64_t{0}, number).is_err()) return ::foundation::core::none;
    HostPurgerClaim::note_user_(number);
    return ::foundation::core::some(HostPurgerClaim{number});
}

HostPurgerClaim::~HostPurgerClaim() {
    if (number_ != 0) static_cast<void>(detail::purger_claim_cell.holder.cas_acq_rel(number_, std::uint64_t{0}));
}

bool HostPurgerClaim::try_use() const noexcept {
    if (detail::purger_claim_cell.holder.load_acquire() != number_) return false;
    note_user_(number_);
    return true;
}

// A pipeline asks for its purger after each message, so a thread that used it last writes nothing.
void HostPurgerClaim::note_user_(std::uint64_t number) noexcept {
    detail::PurgerClaimCell& cell = detail::purger_claim_cell;
    ::foundation::core::ThreadIdentity const caller = ::foundation::core::calling_thread_identity();
    if (cell.used.load_acquire() == number && cell.user.load_acquire() == caller) return;
    cell.user.store_release(caller);
    cell.used.store_release(number);
}

HostChunkPurger::~HostChunkPurger() {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    if (box_start_.is_none() || !claim_.try_use()) return;
    // The heaps would wait for an open chain with no purger, so the end waits for the turn.
    while (!Door::try_run_with_(
        [](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept { Door::close_boxes_(turn); }))
        CRUCIBLE_SPIN_PAUSE;
}

::foundation::alloc::PurgeStep HostChunkPurger::step_(::foundation::alloc::FlipNews news) noexcept {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    if (!claim_.try_use())
        return ::foundation::alloc::PurgeStep{.progress = ::foundation::alloc::PurgeProgress::flipped};
    ::foundation::alloc::PurgeStep step{};
    static_cast<void>(Door::try_run_with_([&step, news](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept {
        step = Door::purge_(turn, news);
    }));
    return step;
}

void HostChunkPurger::tell_period_() noexcept {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    if (!claim_.try_use()) return;
    static_cast<void>(Door::try_run_with_(
        [](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept { Door::tell_period_(turn); }));
}

::foundation::alloc::PurgeStep HostChunkPurger::offer_ready_(::foundation::core::ElementCount pages) noexcept {
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    if (!claim_.try_use())
        return ::foundation::alloc::PurgeStep{.progress = ::foundation::alloc::PurgeProgress::flipped};
    ::foundation::alloc::PurgeStep step{};
    static_cast<void>(Door::try_run_with_([&step, pages](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept {
        step = Door::offer_ready_(turn, pages);
    }));
    return step;
}

::foundation::core::Option<::foundation::alloc::PurgeStep>
HostChunkPurger::purge_at_(MonotonicReading const& now) noexcept {
    using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
    if (!claim_.try_use()) return Stepped{};
    if (period_start_.is_none()) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        return Stepped{};
    }
    bool const is_step_due =
        last_progress_ == ::foundation::alloc::PurgeProgress::carried || has_passed(period_start_, decay_, now);
    if (!is_step_due && !has_passed(box_start_, box_wait_, now)) return Stepped{};
    using Door = ::foundation::alloc::HostChunkPurgeDoor;
    ::foundation::alloc::PurgeStep step{};
    has_lost_turn_ = !Door::try_run_with_(
        [this, &step, &now, is_step_due](::foundation::alloc::HostPurgeTurnProof const& turn) noexcept {
            serve_boxes_(turn, now);
            if (is_step_due) step = Door::purge_(turn, ::foundation::alloc::FlipNews::heaps_too);
        });
    if (has_lost_turn_ || !is_step_due) return Stepped{};
    last_progress_ = step.progress;
    if (step.progress == ::foundation::alloc::PurgeProgress::flipped) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        // A heap with a due page fills its boxes after the flip.  A heap whose step goes on fills them too, and
        // it tells no due page of this flip.  With neither one, the next look is the one of the next step.
        bool const awaits_boxes = step.has_due_pages || has_step_rest_;
        if (box_wait_ > kBoxWait) box_wait_ = awaits_boxes ? kBoxWait : decay_;
        has_step_rest_ = false;
    }
    return Stepped::some(step);
}

void HostChunkPurger::serve_boxes_(::foundation::alloc::HostPurgeTurnProof const& turn,
                                   MonotonicReading const& now) noexcept {
    switch (::foundation::alloc::HostChunkPurgeDoor::serve_boxes_(turn)) {
        case ::foundation::alloc::BoxService::has_rest:
            box_wait_ = ::foundation::os::Nanoseconds{std::uint64_t{0}};
            break;
        case ::foundation::alloc::BoxService::step_goes_on:
            box_wait_ = kBoxWait;
            has_step_rest_ = true;
            break;
        case ::foundation::alloc::BoxService::served_each:
            box_wait_ = kBoxWait;
            break;
        case ::foundation::alloc::BoxService::found_none:
        default:
            // A wait of a decay time or more ends at a flip, so it grows no more.
            if (box_wait_.raw() == 0) {
                box_wait_ = kBoxWait;
            } else if (box_wait_ < decay_) {
                box_wait_ = ::foundation::os::Nanoseconds{2 * box_wait_.raw()};
            }
            break;
    }
    box_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
}

::foundation::alloc::PurgeCensus HostChunkPurger::trim_() noexcept {
    ::foundation::alloc::PurgeCensus total{};
    std::uint32_t flips = 0;
    while (flips < 2) {
        ::foundation::alloc::PurgeStep const step = step_(::foundation::alloc::FlipNews::heaps_too);
        total = ::foundation::alloc::add_census(total, step.census);
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
    }
    last_progress_ = ::foundation::alloc::PurgeProgress::flipped;
    return total;
}

::foundation::os::Nanoseconds HostChunkPurger::time_to_next_step(MonotonicReading const& now) const noexcept {
    if (has_lost_turn_) return kBoxWait;
    if (period_start_.is_none() || last_progress_ == ::foundation::alloc::PurgeProgress::carried) {
        return ::foundation::os::Nanoseconds{std::uint64_t{0}};
    }
    // The arms read copies of the two times, so they reach no writer of the period.
    ::foundation::os::Nanoseconds const decay = decay_;
    ::foundation::os::Nanoseconds const box_wait = box_wait_;
    ::foundation::os::Nanoseconds const step = period_start_.match(
        [decay, &now](MonotonicReading const& start) noexcept { return rest_of(start, decay, now); },
        [decay]() noexcept { return decay; });
    return box_start_.match(
        [box_wait, step, &now](MonotonicReading const& start) noexcept {
            ::foundation::os::Nanoseconds const look = rest_of(start, box_wait, now);
            return look < step ? look : step;
        },
        [step]() noexcept { return step; });
}

}  // namespace fixy::pages

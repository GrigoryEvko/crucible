// The compile-time checks of crucible/LogKeeper.h.  Each decision of the publish stage on the
// memory of the metadata log runs here with times that no clock gave.

#include <crucible/LogKeeper.h>
#include <crucible/MetaLog.h>

#include <cstdint>

namespace crucible::detail {

namespace {

using ::foundation::os::Nanoseconds;

constexpr uint64_t kLeast = kLeastLook.raw();
constexpr uint64_t kMost = kMostLook.raw();
// The records of four ready segments.
constexpr uint64_t kReady = 4 * MetaLog::SEGMENT_RECORDS;
constexpr uint64_t kLargest = ::fixy::max_of<uint64_t>;

// ── Time from one look to the next ──────────────────────────────────────

[[nodiscard]] consteval uint64_t look(uint64_t records, uint64_t elapsed, uint64_t ready) noexcept {
    return look_after({.records = ::fixy::ElementCount{records}, .elapsed = Nanoseconds{elapsed}},
                      ::fixy::ElementCount{ready})
        .raw();
}

// One record in 5 us: the ready records last for 81.92 ms, and the look comes after half of it.
static_assert(look(20000, 100 * kLeast, kReady) == 40960000);

// A producer that stands still: each look comes after two times the time of the last one, up to
// the most.
static_assert(look(0, kLeast, kReady) == 2 * kLeast && look(0, 8 * kLeast, kReady) == 16 * kLeast);
static_assert(look(0, kMost, kReady) == kMost && look(0, kLargest, kReady) == kMost);

// A slow pace says little of a longer time, so two times the elapsed time bounds it too.
static_assert(look(1, kLeast, kReady) == 2 * kLeast);

// No elapsed time gives no pace, and no ready record gives no time: the look comes soon.
static_assert(look(0, 0, kReady) == kLeast && look(5, 0, kReady) == kLeast);
static_assert(look(1000, 100 * kLeast, 0) == kLeast);

// The largest values wrap at no step.
static_assert(look(1, kLargest, kLargest) == kMost && look(kLargest, kLargest, kLargest) == kLeast);
static_assert(look(kLargest, kLeast, kReady) == kLeast);

// Over a wide range of paces and leads, the time stays between its two limits.  Up to the next
// look, the producer appends at the pace at most half of the ready records, unless the least time
// set it, and the time is at most two times the elapsed one.  The product of the test fits 64 bits.
[[nodiscard]] consteval bool lasts_no_longer_than_the_ready_records() noexcept {
    for (uint64_t records = 0; records <= (uint64_t{1} << 24); records = records == 0 ? 1 : records * 3) {
        for (uint64_t elapsed = 1000; elapsed <= 4 * kMost; elapsed *= 7) {
            for (uint64_t ready = 0; ready <= MetaLog::MOST_READY * MetaLog::SEGMENT_RECORDS;
                 ready += MetaLog::SEGMENT_RECORDS) {
                uint64_t const after = look(records, elapsed, ready);
                if (after < kLeast || after > kMost) return false;
                if (after != kLeast && (after * records > ready / 2 * elapsed || after > 2 * elapsed)) return false;
            }
        }
    }
    return true;
}
static_assert(lasts_no_longer_than_the_ready_records());

// The fastest programs of PyTorch give a record in about 150 ns.  Half of the ready segments of a
// program that records then lasts for more than the least time.
static_assert(kReady / 2 * 150 > kLeast);

// ── Lead before a build ─────────────────────────────────────────────────

[[nodiscard]] consteval uint64_t lead(uint64_t records, uint64_t elapsed, uint64_t held) noexcept {
    return lead_before_build({.records = ::fixy::ElementCount{records}, .elapsed = Nanoseconds{elapsed}},
                             ::fixy::ElementCount{held})
        .raw();
}

// Four records in each microsecond, and 240,000 held records: the build takes 86.4 ms, and 345,600
// records come in it.  A program at a tenth of the pace gets a tenth of the lead.
static_assert(lead(4000, kLeast, 240000) == 345600 && lead(400, kLeast, 240000) == 34560);
// No pace, no held record or a producer that stands still gives no lead.
static_assert(lead(4000, 0, 240000) == 0 && lead(4000, kLeast, 0) == 0 && lead(0, kLeast, 240000) == 0);
// The largest values wrap at no step.
static_assert(lead(kLargest, 1, kLargest) == kLargest);

// The stages follow a program with an op of four records in 600 ns, and not one with an op in 500 ns.  The
// answer is the same for a count of held records from the start of an iteration and from its end.
[[nodiscard]] consteval bool outruns(uint64_t held, uint64_t nanos_of_op) noexcept {
    return outruns_the_stages(::fixy::ElementCount{held}, ::fixy::ElementCount{lead(4000, 1000 * nanos_of_op, held)});
}
static_assert(!outruns(16384, 1000) && !outruns(16384, 600) && outruns(16384, 500) && outruns(16384, 100));
static_assert(!outruns(240000, 1000) && !outruns(240000, 600) && outruns(240000, 500) && outruns(240000, 100));
// No held record tells nothing, and the largest values wrap at no step.
static_assert(!outruns_the_stages(::fixy::ElementCount{0}, ::fixy::ElementCount{0}));
static_assert(outruns_the_stages(::fixy::ElementCount{1}, ::fixy::ElementCount{kLargest}));
static_assert(!outruns_the_stages(::fixy::ElementCount{kLargest}, ::fixy::ElementCount{kLargest}));

// The first tell knows no pace.  Each later one takes the pace since the tell before, so a pause gives
// a small lead, and a time before the last tell gives none.
[[nodiscard]] consteval bool takes_the_pace_between_two_tells() noexcept {
    LogKeeper keeper{};
    auto const tell = [&keeper](uint64_t now, uint64_t head) noexcept {
        return keeper.note_tell(Nanoseconds{now}, MetaIndex{head}, ::fixy::ElementCount{240000}).raw();
    };
    if (tell(kLeast, 1000) != 0) return false;
    if (tell(2 * kLeast, 5000) != 345600) return false;
    if (tell(1002 * kLeast, 9000) != 345) return false;
    return tell(kLeast, 13000) == 0 && tell(2 * kLeast, 17000) == 345600;
}
static_assert(takes_the_pace_between_two_tells());

// ── Turns of a park ─────────────────────────────────────────────────────

[[nodiscard]] constexpr LogSight in_a_build(uint64_t head) noexcept {
    return {.head = MetaIndex{head}, .ready = ::fixy::ElementCount{kReady}, .has_large_build = true};
}
[[nodiscard]] consteval LogSight in_no_build(uint64_t head) noexcept {
    return {.head = MetaIndex{head}, .ready = ::fixy::ElementCount{kReady}, .has_large_build = false};
}
[[nodiscard]] constexpr bool provisions(LogTurn const& turn, uint64_t wait) noexcept {
    return turn.work == LogWork::provision && turn.wait.raw() == wait;
}
// The turn of a park with no work: the stage parks for the most time.
[[nodiscard]] constexpr bool only_parks(LogTurn const& turn) noexcept {
    return turn.work == LogWork::none && turn.wait.raw() == kMost;
}

// With no large build, a program that records costs no look and no step.
[[nodiscard]] consteval bool looks_at_no_time_outside_a_build() noexcept {
    LogKeeper keeper{};
    for (uint64_t turn = 0; turn < 100; ++turn) {
        if (!only_parks(keeper.take(Nanoseconds{turn * kLeast}, in_no_build(turn * 1000)))) return false;
        keeper.note_message();
    }
    return true;
}
static_assert(looks_at_no_time_outside_a_build());

// The turn of a look that gives the time of the park.  A look that finds fewer ready records than its
// lead gives no time, and the turn after it, at the same time, gives it.
[[nodiscard]] constexpr LogTurn look_at(LogKeeper& keeper, uint64_t now, uint64_t head) noexcept {
    LogTurn const turn = keeper.take(Nanoseconds{now}, in_a_build(head));
    return turn.wait.raw() == 0 ? keeper.take(Nanoseconds{now}, in_a_build(head)) : turn;
}

// The first look of a build comes after the least time.  A pace of 2,730 records in a millisecond
// then moves the looks to 3 ms, after a time in which a quarter of the build bounds them.  A producer
// that stops moves them apart up to the most.  The first look after it goes on brings them back.
[[nodiscard]] consteval bool follows_the_pace_in_a_build() noexcept {
    LogKeeper keeper{};
    uint64_t const first = 50 * kLeast;
    uint64_t now = first;
    uint64_t head = 0;
    if (!provisions(keeper.take(Nanoseconds{now}, in_a_build(head)), kLeast)) return false;
    uint64_t wait = kLeast;
    for (uint64_t turn = 0; turn < 20; ++turn) {
        now += wait;
        head += 2730 * wait / kLeast;
        wait = look_at(keeper, now, head).wait.raw();
        uint64_t const part = ::fixy::max((now - first) / kLookPartOfBuild, kLeast);
        if (wait > ::fixy::min(part, 3 * kLeast + kLeast / 100)) return false;
        if (part > 4 * kLeast && wait < 2 * kLeast) return false;
    }
    for (uint64_t turn = 0; turn < 12; ++turn) {
        now += wait;
        uint64_t const next = look_at(keeper, now, head).wait.raw();
        if (next != ::fixy::min(2 * wait, kMost)) return false;
        wait = next;
    }
    now += wait;
    head += 2730 * wait / kLeast;
    wait = look_at(keeper, now, head).wait.raw();
    return wait <= 3 * kLeast + kLeast / 100;
}
static_assert(follows_the_pace_in_a_build());

// The lead of a look is the count of the records since the first look of the build.  A look with fewer ready
// records gives no time one time, and the turn after it gives the time with the same lead.  A message ends
// the lead, and a turn outside a build has none.
[[nodiscard]] consteval bool leads_by_the_records_of_the_build() noexcept {
    LogKeeper keeper{};
    if (keeper.take(Nanoseconds{kLeast}, in_a_build(1000)).lead.raw() != 0) return false;
    LogTurn const small = keeper.take(Nanoseconds{2 * kLeast}, in_a_build(1000 + kReady));
    if (small.lead.raw() != kReady || small.wait.raw() == 0) return false;
    LogTurn const large = keeper.take(Nanoseconds{3 * kLeast}, in_a_build(1000 + 2 * kReady));
    if (large.lead.raw() != 2 * kReady || large.wait.raw() != 0 || large.work != LogWork::provision) return false;
    LogTurn const after = keeper.take(Nanoseconds{3 * kLeast}, in_a_build(1000 + 2 * kReady));
    if (after.lead.raw() != 2 * kReady || after.wait.raw() != kLeast) return false;
    if (keeper.take(Nanoseconds{4 * kLeast}, in_no_build(1000 + 2 * kReady)).lead.raw() != 0) return false;
    if (look_at(keeper, 5 * kLeast, 1000 + 3 * kReady).lead.raw() != 0) return false;
    keeper.note_message();
    return look_at(keeper, 6 * kLeast, 1000 + 4 * kReady).lead.raw() == 0;
}
static_assert(leads_by_the_records_of_the_build());

// At the end of a build of 20 ms or more, the lead of the last look less the records after it lasts for
// half of the time of the build.  So the first half of a packing of that length finds its segments ready.
[[nodiscard]] consteval bool covers_the_start_of_the_packing_after_a_build() noexcept {
    for (uint64_t pace = 50; pace <= 6400; pace *= 2) {
        for (uint64_t build = 20 * kLeast; build <= 640 * kLeast; build *= 2) {
            LogKeeper keeper{};
            uint64_t now = 0;
            uint64_t seen = 0;
            LogTurn turn = look_at(keeper, now, 0);
            while (now + turn.wait.raw() < build) {
                now += turn.wait.raw();
                seen = pace * (now / 1000) / (kLeast / 1000);
                turn = look_at(keeper, now, seen);
            }
            uint64_t const records = pace * (build / 1000) / (kLeast / 1000);
            if ((turn.lead.raw() - (records - seen)) * 2 < records) return false;
        }
    }
    return true;
}
static_assert(covers_the_start_of_the_packing_after_a_build());

// A park that a job of the owner ends early leaves the rest of its time, and it moves no look.  The
// looks of the next build start again.
[[nodiscard]] consteval bool keeps_the_time_of_a_look() noexcept {
    LogKeeper keeper{};
    static_cast<void>(keeper.take(Nanoseconds{0}, in_a_build(0)));
    if (!provisions(keeper.take(Nanoseconds{kLeast / 4}, in_a_build(9)), 3 * kLeast / 4)) return false;
    if (!provisions(keeper.take(Nanoseconds{kLeast}, in_a_build(9)), kLeast)) return false;
    static_cast<void>(keeper.take(Nanoseconds{2 * kLeast}, in_no_build(9)));
    if (!provisions(keeper.take(Nanoseconds{500 * kLeast}, in_a_build(9)), kLeast)) return false;
    // A time before the last look starts the looks again.
    return provisions(keeper.take(Nanoseconds{400 * kLeast}, in_a_build(9)), kLeast);
}
static_assert(keeps_the_time_of_a_look());

// A program that stands still moves the looks of a build apart.  The message of that build ends
// them, also when the next large build starts before the stage parks again.  So the first look of
// the next build comes after the least time.
[[nodiscard]] consteval bool starts_the_looks_again_at_a_message() noexcept {
    LogKeeper keeper{};
    uint64_t now = 0;
    uint64_t wait = 0;
    while (wait != kMost) {
        wait = keeper.take(Nanoseconds{now}, in_a_build(0)).wait.raw();
        now += wait;
    }
    keeper.note_message();
    return provisions(keeper.take(Nanoseconds{now - kMost / 2}, in_a_build(0)), kLeast);
}
static_assert(starts_the_looks_again_at_a_message());

// A rest begins one time, at the first park a delay after the first park with no message.  A
// message ends it, and a build holds it back.
[[nodiscard]] consteval bool begins_a_rest_one_time() noexcept {
    LogKeeper keeper{};
    uint64_t now = 7;
    for (uint64_t round = 0; round < 3; ++round) {
        uint64_t const first = now;
        if (!only_parks(keeper.take(Nanoseconds{first}, in_no_build(0)))) return false;
        if (!only_parks(keeper.take(Nanoseconds{first + kLogRestDelay.raw() - 1}, in_no_build(0)))) return false;
        now = first + kLogRestDelay.raw();
        if (!provisions(keeper.take(Nanoseconds{now}, in_a_build(0)), kLeast)) return false;
        LogTurn const rest = keeper.take(Nanoseconds{now}, in_no_build(0));
        if (rest.work != LogWork::give_back || rest.wait.raw() != 0) return false;
        for (uint64_t turn = 0; turn < 5; ++turn) {
            now += kMost;
            if (!only_parks(keeper.take(Nanoseconds{now}, in_no_build(0)))) return false;
        }
        keeper.note_message();
    }
    return true;
}
static_assert(begins_a_rest_one_time());

}  // namespace

}  // namespace crucible::detail

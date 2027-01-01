// The merge of session event logs (merge_session_logs of
// fixy/session/EventLog.h): the loser tree against the scan that takes the
// first least head for each event.
//
// Each set holds k logs of 10^4 events, k = 8, 64 and 224, with steps from
// Philox that go up by 0, 1 or 2, so a log holds ties, and the logs share
// steps.  A row merges the whole set in each body, with the allocation of the
// output.  The scan does about k compares for each event, and the tree about
// ceil(log2 k).  The two rows of two logs set the tree beside
// std::ranges::merge of two copies of the logs (bench_session_log_merge_reference.cpp).
//
// The four rows of the output of 224 logs measure the pages of the output of
// that merge, with no merge: the build of the events of an array from the
// heap door, and the write of the same bytes into a fresh Reservation of
// foundation/os/PageSource.h at the first touch, after a populate, and on
// huge pages.  They are the evidence of the cost of the faults of a large
// block, for the allocator.

#include <fixy/Core.h>
#include <fixy/session/EventLog.h>

#include <foundation/core/Philox.h>
#include <foundation/os/PageSource.h>
#include <foundation/effects/Ctx.h>

#include "bench_harness.h"
#include "bench_session_log_merge_reference.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace s = ::fixy::session;

using Prefix = s::SessionEventLog::events_type;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;
constexpr std::uint64_t kSeed = 0x5EED108700000002ULL;
constexpr std::size_t kEventsPerLog = 10000;

[[nodiscard]] std::uint32_t word_at(std::uint64_t place) noexcept {
    ::foundation::core::Philox4x32::Counter const block = ::foundation::core::Philox4x32::generate(place, kSeed);
    return block.at(::fixy::index<0>());
}

// Writes kEventsPerLog events to a log, with steps that go up by 0, 1 or 2.
void fill_log(s::SessionEventLog& log, std::size_t log_place) noexcept {
    s::SessionEventWriter writer = s::mint_session_event_writer(kAlloc, log);
    std::uint64_t step = 1 + (word_at(log_place << 24U) % 4U);
    for (std::size_t event = 0; event < kEventsPerLog; ++event) {
        writer.record(s::SessionEvent::cipher_event(s::SessionOp::StorePending, s::StepId{step},
                                                    s::StateHash{std::uint64_t{log_place}},
                                                    s::CipherEventOrder{std::uint64_t{event}}));
        step += word_at((log_place << 24U) + event + 1) % 3U;
    }
}

// The logs of one set.
[[nodiscard]] ::fixy::HeapArray<s::SessionEventLog> build_logs(std::size_t log_count) noexcept {
    ::fixy::HeapArray<s::SessionEventLog> logs = ::fixy::mint_heap_array_with<s::SessionEventLog>(
        kAlloc, ::fixy::HeapCount<s::SessionEventLog>::expect_fits(log_count, "the count of the test fits a layout"),
        [](std::size_t place) noexcept { return s::SessionEventLog{s::SessionTagId{place + 1}}; });
    for (std::size_t place = 0; place < log_count; ++place) {
        logs.with_element(
            place, [place](s::SessionEventLog& log) noexcept { fill_log(log, place); },
            [] noexcept { ::fixy::fatal("a place of a log lies below the count of the logs"); });
    }
    return logs;
}

// The prefix of each log of a set, which borrows the set.
[[nodiscard]] ::fixy::HeapArray<Prefix> prefixes_of(::fixy::HeapArray<s::SessionEventLog> const& logs
                                                    CRUCIBLE_LIFETIMEBOUND) noexcept {
    return ::fixy::mint_heap_array_with<Prefix>(
        kAlloc, ::fixy::HeapCount<Prefix>::expect_fits(logs.size(), "the count of the test fits a layout"),
        [&logs](std::size_t place) noexcept { return logs.get(place).expect("a log of the set")->events(); });
}
void prefixes_of(::fixy::HeapArray<s::SessionEventLog> const&&) =
    delete("the prefixes borrow the logs, and a temporary set of logs ends before them");

// The scan form of the merge: for each event, the first log whose head has
// the least step.  Complexity: O(n * k).
[[nodiscard]] ::fixy::HeapArray<s::SessionEvent> scan_merge(::fixy::View<Prefix const> logs) noexcept {
    std::size_t total = 0;
    for (Prefix const& log : logs)
        total += log.size();
    ::fixy::HeapArray<std::size_t> next = ::fixy::mint_heap_array(
        kAlloc, ::fixy::HeapCount<std::size_t>::expect_fits(logs.size(), "the count of the test fits a layout"),
        std::size_t{0});
    ::fixy::HeapArray<s::SessionEvent> events = ::fixy::mint_heap_array(
        kAlloc, ::fixy::HeapCount<s::SessionEvent>::expect_fits(total, "the count of the test fits a layout"),
        s::SessionEvent::close(s::no_role, s::no_role));
    for (std::size_t place = 0; place < total; ++place) {
        std::size_t chosen = logs.size();
        s::StepId least{std::uint64_t{0}};
        for (std::size_t index = 0; index < logs.size(); ++index) {
            Prefix const& log = *logs.get(index).expect("a log of the scan");
            std::size_t const at = *next.get(index).expect("a head of the scan");
            if (at == log.size()) continue;
            s::StepId const step = log.get(at).expect("a head with an event")->step_id();
            if (chosen == logs.size() || ::fixy::Ascending{}(step, least)) {
                chosen = index;
                least = step;
            }
        }
        std::size_t const at = *next.get(chosen).expect("the chosen head");
        events.set(place, *logs.get(chosen).expect("the chosen log")->get(at).expect("the chosen event"));
        next.set(chosen, at + 1);
    }
    return events;
}

enum class MergeForm : std::uint8_t {
    Scan,
    Tree
};

[[nodiscard]] bench::Report merge_row(::fixy::HeapArray<Prefix> const& prefixes, MergeForm form) {
    std::size_t const log_count = prefixes.size();
    bench::Run row{bench::format_name("merge {} logs of 10^4 events: {}", log_count,
                                      form == MergeForm::Scan ? ::fixy::TextView{"scan"} : ::fixy::TextView{"tree"})};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(row.core(core));
    static_cast<void>(row.samples(log_count >= 64 ? 9 : 31).warmup(1).batch(1));
    return row.measure([&prefixes, form] {
        ::fixy::HeapArray<s::SessionEvent> const merged =
            form == MergeForm::Scan ? scan_merge(prefixes.view()) : s::merge_session_logs(kAlloc, prefixes.view());
        bench::do_not_optimize(merged.size());
    });
}

// The events of the output of the merge of 224 logs of 10^4 events.
constexpr std::size_t kWideEvents = 224 * kEventsPerLog;
constexpr std::size_t kWideBytes = kWideEvents * sizeof(s::SessionEvent);

// A row of the pages of the output, with the samples of a wide merge.
[[nodiscard]] bench::Run output_row(::fixy::TextView name) noexcept {
    bench::Run row{name};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(row.core(core));
    static_cast<void>(row.samples(9).warmup(1).batch(1));
    return row;
}

// The build of an array of the events of a wide merge from the heap door, with
// no merge: the allocation and the first write of each page of the output.
[[nodiscard]] bench::Report build_output_row() {
    return output_row(::fixy::TextView{"output of 224 logs: build of the array, no merge"}).measure([] {
        ::fixy::HeapArray<s::SessionEvent> const built = ::fixy::mint_heap_array_with<s::SessionEvent>(
            kAlloc, ::fixy::HeapCount<s::SessionEvent>::constant<kWideEvents>(),
            [](std::size_t) noexcept { return s::SessionEvent::close(s::no_role, s::no_role); });
        bench::do_not_optimize(built.size());
    });
}

// How a fresh Reservation gets the frames of its pages before the write.
enum class PageForm : std::uint8_t {
    FirstTouch,
    Populate,
    Huge
};

// The write of the bytes of the output into a fresh Reservation: each page
// faults in at its first touch, after a populate (MADV_POPULATE_WRITE), or on
// huge pages (MADV_HUGEPAGE before the commit).  The end of the reservation
// unmaps it in each body.
[[nodiscard]] bench::Report reservation_row(PageForm form) {
    ::fixy::TextView const name =
        form == PageForm::FirstTouch ? ::fixy::TextView{"output of 224 logs: reservation, write at the first touch"}
        : form == PageForm::Populate ? ::fixy::TextView{"output of 224 logs: reservation, populate, write"}
                                     : ::fixy::TextView{"output of 224 logs: reservation on huge pages, write"};
    return output_row(name).measure([form] {
        ::foundation::os::Reservation reservation =
            ::foundation::os::reserve(::foundation::core::ByteCount{kWideBytes},
                                      form == PageForm::Huge ? ::foundation::os::ReserveAlignment::huge_page
                                                             : ::foundation::os::ReserveAlignment::page)
                .expect("the host gives a reservation of the output");
        if (form == PageForm::Huge) {
            bench::do_not_optimize(
                reservation.advise_huge(reservation.whole(), ::foundation::os::Placement::unknown()));
        }
        ::foundation::os::CommittedRange const committed =
            reservation.commit(reservation.whole()).expect("the host commits the pages of the output");
        if (form == PageForm::Populate) bench::do_not_optimize(reservation.populate(committed).is_ok());
        ::foundation::core::fill(reservation.bytes_of(committed), std::uint8_t{1});
        bench::do_not_optimize(reservation.size().raw());
    });
}

}  // namespace

int main() {
    ::fixy::HeapArray<s::SessionEventLog> const two_logs = build_logs(2);
    ::fixy::HeapArray<s::SessionEventLog> const eight_logs = build_logs(8);
    ::fixy::HeapArray<s::SessionEventLog> const sixty_four_logs = build_logs(64);
    ::fixy::HeapArray<s::SessionEventLog> const wide_logs = build_logs(224);
    ::fixy::HeapArray<Prefix> const two = prefixes_of(two_logs);
    ::fixy::HeapArray<Prefix> const eight = prefixes_of(eight_logs);
    ::fixy::HeapArray<Prefix> const sixty_four = prefixes_of(sixty_four_logs);
    ::fixy::HeapArray<Prefix> const wide = prefixes_of(wide_logs);
    // The two logs as contiguous runs, for the reference.
    ::fixy::HeapArray<s::SessionEvent> const left =
        s::merge_session_logs(kAlloc, two.view().window(0, 1).expect("the first of two logs"));
    ::fixy::HeapArray<s::SessionEvent> const right =
        s::merge_session_logs(kAlloc, two.view().window(1, 1).expect("the second of two logs"));
    ::fixy::FixedArray<bench::Report, 13> reports{
        merge_row(two, MergeForm::Scan),
        merge_row(two, MergeForm::Tree),
        bench_session_log_merge_reference::std_merge_of_two_logs(left.view(), right.view()),
        merge_row(eight, MergeForm::Scan),
        merge_row(eight, MergeForm::Tree),
        merge_row(sixty_four, MergeForm::Scan),
        merge_row(sixty_four, MergeForm::Tree),
        merge_row(wide, MergeForm::Scan),
        merge_row(wide, MergeForm::Tree),
        build_output_row(),
        reservation_row(PageForm::FirstTouch),
        reservation_row(PageForm::Populate),
        reservation_row(PageForm::Huge),
    };
    bench::emit_reports_text(reports.view());
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

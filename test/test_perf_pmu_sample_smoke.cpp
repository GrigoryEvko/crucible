#include <crucible/perf/PmuSample.h>

#include <cstdint>
#include <type_traits>
#include <utility>
#include "door_keys.h"
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Sched.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

static_assert(sizeof(crucible::perf::PmuSampleEvent) == 32,
              "PmuSampleEvent must be 32 B = ip(8) + tid(4) + event_type(1) + "
              "_pad[3] + ts_ns(8) + commit(8). The size divides the 64-byte cache "
              "line, so no slot straddles two lines");

static_assert(offsetof(crucible::perf::PmuSampleEvent, ip) == 0, "ip must be at offset 0");
static_assert(offsetof(crucible::perf::PmuSampleEvent, tid) == 8, "tid must be at offset 8");
static_assert(offsetof(crucible::perf::PmuSampleEvent, event_type) == 12, "event_type must be at offset 12");
static_assert(offsetof(crucible::perf::PmuSampleEvent, ts_ns) == 16,
              "ts_ns must be at offset 16 — the third u64-aligned slot");
static_assert(offsetof(crucible::perf::PmuSampleEvent, commit) == 24,
              "commit must be at offset 24. The program takes the slot through it "
              "before each other field and ends the write through it, so a reorder "
              "lets a reader take the ticket from another field");

static_assert(sizeof(crucible::perf::PmuSampleHeader) == 64,
              "PmuSampleHeader must be exactly one cache line so the events "
              "array starts at offset 64");

// The events array starts at offset 64, right after the header, so slot N
// begins at byte 64 + 32*N.
static_assert(64 % sizeof(crucible::perf::PmuSampleEvent) == 0,
              "the 64-byte cache line must divide evenly by the event size, "
              "otherwise events straddle cache-line boundaries and become "
              "torn-readable");

static_assert(crucible::perf::PMU_SAMPLE_MASK == 32767,
              "PMU_SAMPLE_MASK = PMU_SAMPLE_CAPACITY - 1 and assumes a "
              "power-of-two capacity, so slot = idx & mask is one bitwise AND");

// These numeric values travel over the wire, so renumbering them silently
// attributes samples to the wrong event type.

static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::LlcMiss) == 2);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::BranchMiss) == 3);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::DtlbMiss) == 4);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::IbsOp) == 5);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::IbsFetch) == 6);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::MajorPageFault) == 7);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::CpuMigration) == 8);
static_assert(static_cast<uint8_t>(crucible::perf::PmuEventType::AlignmentFault) == 9);

static_assert(!std::is_copy_constructible_v<crucible::perf::PmuSample>,
              "PmuSample owns a unique BPF object, perf-event descriptors and an "
              "mmap. Copying would double-close, so the deleted copy constructor "
              "is load-bearing");

static_assert(std::is_move_constructible_v<crucible::perf::PmuSample>,
              "PmuSample must be movable so it can be emplaced into a "
              "process-wide std::optional");

struct DummyState {};
static_assert(sizeof(crucible::perf::PmuSample) == sizeof(::fixy::Option<::fixy::Box<DummyState>>),
              "PmuSample must equal the size of an Option of a Box of its state.  A larger size "
              "means that a field was added");

}  // namespace

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
namespace {

using crucible::perf::PmuEventType;

constexpr ::fixy::FixedArray<PmuEventType, 8> kEachType{
    PmuEventType::LlcMiss,  PmuEventType::BranchMiss,     PmuEventType::DtlbMiss,     PmuEventType::IbsOp,
    PmuEventType::IbsFetch, PmuEventType::MajorPageFault, PmuEventType::CpuMigration, PmuEventType::AlignmentFault};

// The forced moves of the calling thread between two CPUs.
constexpr std::uint64_t kMoves = 20;

// Moves the calling thread to the CPU 0 and to the CPU 1 in turns.  False on a host
// that does not let it run on both.
[[nodiscard]] bool force_moves() noexcept {
    namespace ml = ::foundation::algebra::lattices;
    constexpr auto key = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;
    ::fixy::BgDrainCtx const ctx{::foundation::effects::testing::bg()};
    for (std::uint64_t move = 0; move < kMoves; move += 2) {
        if (::fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(ctx, key).is_err()) return false;
        if (::fixy::sched::mint_affinity<ml::AffinityMask::single(1)>(ctx, key).is_err()) return false;
    }
    return true;
}

// The migration samples with the address zero among the records from the ticket first on.
[[nodiscard]] std::uint64_t count_migrations(crucible::perf::PmuSample const& hub, std::uint64_t first) noexcept {
    using Event = crucible::perf::PmuSampleEvent;
    std::uint64_t const end = hub.timeline_write_index();
    std::uint64_t found = 0;
    for (auto const ring : hub.timeline_view().window<crucible::perf::PMU_SAMPLE_CAPACITY>(0)) {
        for (std::uint64_t position = first; position < end; ++position) {
            for (Event const event :
                 ring.template read_ticket<&Event::commit>(::fixy::mmap::RingTicket::mask(position))) {
                bool const is_migration = event.event_type == static_cast<uint8_t>(PmuEventType::CpuMigration);
                if (is_migration && event.ip == 0) ++found;
            }
        }
    }
    return found;
}

}  // namespace
#endif

int main() {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    ::fixy::Option<crucible::perf::PmuSample> loaded = crucible::perf::load_pmu_sample(
        ::fixy::InitLoadCtx{::foundation::effects::testing::init()}, crucible::perf::kQuietLoad);
    static_assert(std::is_same_v<decltype(loaded), ::fixy::Option<crucible::perf::PmuSample>>);
    if (loaded.is_none()) return crucible::test::verdict_of_no_load("perf::load_pmu_sample()");

    {
        crucible::perf::PmuSample hub = std::move(loaded).expect("the test above found the hub");
        const auto attached_refined = hub.attached_programs();
        const auto failures_refined = hub.attach_failures();
        static_assert(
            std::is_same_v<decltype(attached_refined), const ::fixy::Refined<::fixy::bounded_above<8>, std::size_t>>);
        static_assert(
            std::is_same_v<decltype(failures_refined), const ::fixy::Refined<::fixy::bounded_above<8>, std::size_t>>);
        const std::size_t attached = attached_refined.value();
        const std::size_t failures = failures_refined.value();

        // One counter per event specification, and there are eight of them.
        if (attached + failures > 8) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::PmuSample: attached({}) + failures({}) > 8 "
                           "kEventSpecs entries\n",
                           attached, failures);
            return 1;
        }
        // A populated hub means at least one attachment succeeded.
        if (attached == 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::load_pmu_sample() returned populated hub with "
                                              "zero programs — should have been none\n");
            return 1;
        }

        // The view spans the whole ring, not just the written prefix.
        const auto view = hub.timeline_view();
        static_assert(
            std::is_same_v<decltype(view), const ::fixy::mmap::SharedView<const crucible::perf::PmuSampleEvent>>);
        if (view.size() != crucible::perf::PMU_SAMPLE_CAPACITY) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::PmuSample::timeline_view() — expected "
                           "PMU_SAMPLE_CAPACITY ({}) events, got {}\n",
                           crucible::perf::PMU_SAMPLE_CAPACITY, view.size());
            return 1;
        }
        if (view.size() == 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::PmuSample::timeline_view() — should be "
                                              "non-empty when the load gave a hub\n");
            return 1;
        }

        // Each event type tells what the load reached for it, and the counts agree.
        std::size_t types_attached = 0;
        for (PmuEventType const type : kEachType) {
            const crucible::perf::EventAttach attach = hub.attach_of(type);
            const bool is_attached = attach.reach == crucible::perf::EventReach::attached;
            const int error = ::foundation::os::error_number(attach.error);
            if (is_attached) ++types_attached;
            ::fixy::report(::fixy::Sink::Out, "  event type {}: reach {}, error {}\n", static_cast<unsigned>(type),
                           static_cast<unsigned>(attach.reach), error);
            if (is_attached != (error == 0)) {
                ::fixy::report(::fixy::Sink::Err, "PmuSample::attach_of gives an error that does not fit its reach\n");
                return 1;
            }
        }
        if (types_attached != attached) {
            ::fixy::report(::fixy::Sink::Err, "PmuSample::attach_of names {} attached types, and the count is {}\n",
                           types_attached, attached);
            return 1;
        }

        // The migration event samples each forced move of the loading thread, with no
        // user address.  A load of the programs needs CAP_PERFMON, which gives the
        // right to this event too, so a refusal of it is a defect.
        if (hub.attach_of(PmuEventType::CpuMigration).reach != crucible::perf::EventReach::attached) {
            ::fixy::report(::fixy::Sink::Err, "PmuSample loaded, and the kernel refused its migration event\n");
            return 1;
        }
        // The first move can find the thread on its CPU.
        const std::uint64_t first = hub.timeline_write_index();
        if (force_moves()) {
            const std::uint64_t moves = count_migrations(hub, first);
            ::fixy::report(::fixy::Sink::Out, "  {} migration samples for {} forced moves\n", moves, kMoves);
            if (moves + 1 < kMoves) {
                ::fixy::report(::fixy::Sink::Err, "PmuSample lost migrations of the loading thread\n");
                return 1;
            }
        } else {
            ::fixy::report(::fixy::Sink::Out,
                           "  no forced move, because the thread cannot run on both CPU 0 and CPU 1\n");
        }

        const uint64_t write_idx = hub.timeline_write_index();
        static_assert(std::is_same_v<decltype(write_idx), const uint64_t>);
        (void)write_idx;

        // The view starts at the events array, one header past a page-aligned
        // mapping.  Its alignment cannot be checked from here without reaching
        // into the mapping, so only the window of the first event is pinned.
        if (view.window<1>(0).is_none()) {
            ::fixy::report(::fixy::Sink::Err, "perf::PmuSample::timeline_view() — the first event "
                                              "cannot be read when the load gave a hub\n");
            return 1;
        }

        crucible::perf::PmuSample moved_into = std::move(hub);
        const uint64_t write_idx_after = hub.timeline_write_index();
        const auto view_after = hub.timeline_view();
        const auto attached_after = hub.attached_programs();
        const auto failures_after = hub.attach_failures();

        if (write_idx_after != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "PmuSample::timeline_write_index() on moved-from — "
                           "expected 0, got {}\n",
                           write_idx_after);
            return 1;
        }
        if (const uint64_t dropped_after = hub.timeline_dropped(); dropped_after != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "PmuSample::timeline_dropped() on moved-from — "
                           "expected 0, got {}\n",
                           dropped_after);
            return 1;
        }
        if (view_after.size() != 0) {
            ::fixy::report(::fixy::Sink::Err,
                           "PmuSample::timeline_view() on moved-from — expected "
                           "an empty View, got size={}\n",
                           view_after.size());
            return 1;
        }
        if (attached_after.value() != 0u || failures_after.value() != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "PmuSample accessors on moved-from — expected 0, got "
                           "attached={} failures={}\n",
                           attached_after.value(), failures_after.value());
            return 1;
        }
        if (hub.attach_of(PmuEventType::LlcMiss).error != ::foundation::os::Errno::ebadf) {
            ::fixy::report(::fixy::Sink::Err, "PmuSample::attach_of() on moved-from — expected ebadf\n");
            return 1;
        }
        if (moved_into.attached_programs().value() != attached) {
            ::fixy::report(::fixy::Sink::Err,
                           "PmuSample move semantics — recipient lost attached "
                           "count (was {}, now {})\n",
                           attached, moved_into.attached_programs().value());
            return 1;
        }
    }
    ::fixy::check::pass(kTest, "perf::PmuSample smoke OK\n");
    return 0;
#else
    return crucible::test::verdict_of_no_substrate("perf::load_pmu_sample()");
#endif
}

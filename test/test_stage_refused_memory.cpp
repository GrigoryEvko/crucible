// A host that refuses memory to the build stage or to the publish stage.
//
// The program links with a wrapper of each door through which the two stages ask for memory: the two takes of the heap that
// can refuse, the plain one and the one with huge pages, their second request, and the commit of reserved pages.  The
// wrappers refuse the requests of one stage that a case names.  A refusal costs a region and never the process, and a later
// iteration gives the region of a run with no refusal.
//
//   - A build on the thread of the test: each refused request gives NoMemory, and the same state then builds the region.
//   - A packing on the thread of the test: each refused request gives the parts of the region back, and a second packing of
//     these parts gives each slot the offset of a packing with no refusal.
//   - The ops of a work end with their chunks when a column of them is refused.
//   - A pipeline: one refused request at each place of each stage.  Each flush returns, so no count of a marker gets lost.
//   - A pipeline whose stage gets no memory for some hundred iterations, and then has it again.
//   - A publish stage whose purger the host refuses: some hundred messages ask for it some times at most, and the stage
//     asks again when its rest ends.

#include "../src/PlanPacking.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceGraph.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Time.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::BuiltRegion;
using crucible::MetaIndex;
using crucible::PlannedRegion;
using crucible::PlanPacking;
using crucible::RegionPacker;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::test::TraceRig;
using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::Alloc kAlloc = eff::testing::test().alloc;

// The thread whose requests a case counts.  The publish stage makes its purger of the host at its first park.  That time is
// no fixed place between its other requests, so the purger counts for itself.
enum class Asker : std::uint8_t {
    nobody,
    the_test,
    the_build_stage,
    the_publish_stage,
    the_purger,
};

// The requests of the planted thread since the plant, and the run of them that the host refuses.  The requests start at 1.
// The test writes the plan while the stages have no work, and the planted thread counts.
struct Plan final {
    ::foundation::core::Atomic<Asker> asker{Asker::nobody};
    ::foundation::core::Atomic<std::uint64_t> first_refused{0};
    ::foundation::core::Atomic<std::uint64_t> count{0};
    ::foundation::core::Atomic<std::uint64_t> requests{0};
    // The refused blocks of a region since the start of the program.  Only the build asks at the door with huge pages.
    ::foundation::core::Atomic<std::uint64_t> refused_region_blocks{0};
    // True while the planted thread waits in its first request.
    ::foundation::core::Atomic<bool> holds_the_first{false};
};
constinit Plan plan{};

void plant(Asker asker, std::uint64_t first, std::uint64_t count) noexcept {
    plan.requests.store_release(0);
    plan.first_refused.store_release(first);
    plan.count.store_release(count);
    plan.asker.store_release(asker);
}

void pause_a_moment() noexcept { static_cast<void>(::fixy::time::mint_bounded_sleep<100000>(kTest).sleep_for(100000)); }

// Ends the refusals, and gives the count of the requests since the plant.
std::uint64_t lift() noexcept {
    plan.asker.store_release(Asker::nobody);
    return plan.requests.load_acquire();
}

// True when the text of a file comm starts with the name.
[[nodiscard]] bool has_name(::fixy::TextView comm, ::fixy::thread::ThreadName const& name) noexcept {
    ::fixy::FixedText<::fixy::thread::ThreadName::capacity> wanted{};
    for (char const character : name.text) {
        if (character == '\0') break;
        CRUCIBLE_FATAL_INVARIANT(wanted.append(character).is_ok());
    }
    return ::fixy::starts_with(comm, wanted.view());
}

// The stage of the calling thread, by the name that the pipeline gave it.
[[nodiscard]] Asker find_asker() noexcept {
    ::fixy::FixedText<32> comm{};
    if (::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/thread-self/comm", comm).is_err())
        return Asker::the_test;
    if (has_name(comm.view(), BackgroundThread::build_thread_name)) return Asker::the_build_stage;
    if (has_name(comm.view(), BackgroundThread::publish_thread_name)) return Asker::the_publish_stage;
    return Asker::the_test;
}

// The stage of this thread after its first request under a plant, and the answer of its last first request.
constinit thread_local Asker this_asker = Asker::nobody;
constinit thread_local bool refuses_the_second_request = false;

[[nodiscard]] bool refuses_this_request(std::uint64_t bytes) noexcept {
    Asker const asker = plan.asker.load_acquire();
    if (asker == Asker::nobody) return false;
    if (this_asker == Asker::nobody) this_asker = find_asker();
    bool const is_purger = this_asker == Asker::the_publish_stage && bytes == sizeof(::fixy::pages::HostChunkPurger);
    if ((is_purger ? Asker::the_purger : this_asker) != asker) return false;
    std::uint64_t const request = plan.requests.fetch_add_acq_rel(1) + 1;
    while (request == 1 && plan.holds_the_first.load_acquire())
        pause_a_moment();
    return request - plan.first_refused.load_acquire() < plan.count.load_acquire();
}

// The first request of a take.  The answer holds for its second request too.
[[nodiscard]] bool refuses_this_take(std::uint64_t bytes) noexcept {
    refuses_the_second_request = refuses_this_request(bytes);
    return refuses_the_second_request;
}

// The same for the block of a region.
[[nodiscard]] bool refuses_this_region_block(std::uint64_t bytes) noexcept {
    bool const is_refused = refuses_this_take(bytes);
    if (is_refused) static_cast<void>(plan.refused_region_blocks.fetch_add_acq_rel(1));
    return is_refused;
}

// The answer of a wrapper: the refusal, or what the door gives.
template <class Refusal, class Ask>
[[nodiscard]] auto answer(bool is_refused, Refusal refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused) return refusal;
    return ask();
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-stage-memory]: the linker wrap of the doors to the heap and to the pages refuses the requests of a stage")
extern "C" {
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;
using Committed = ::foundation::core::Result<::foundation::os::CommittedRange, ::foundation::os::Errno>;

void* __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept;
HeapTake __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Committed __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept;
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Committed __wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(refuses_this_take(bytes), nullptr, [bytes, alignment] noexcept {
        return __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
            bytes, alignment);
    });
}
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept {
    return answer(refuses_this_region_block(bytes), nullptr, [bytes, alignment, written_now, block] noexcept {
        return __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
            bytes, alignment, written_now, block);
    });
}
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(
        refuses_the_second_request, ::fixy::err(::foundation::alloc::AllocError::out_of_memory),
        [bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
}
Committed __wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept {
    return answer(refuses_this_request(1), ::fixy::err(::foundation::os::Errno::enomem), [&self, &range] noexcept {
        return __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(self, range);
    });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The program of each case: a chain of ops.  Op i reads the output of op i - 1, and each fifth op also the output of op
// i / 2, so some slots live long.  Each output has a storage of its own.
//
// The large program has more storages than half of the first slots of the pointer map, so its build grows the map.  The
// small one has more internal slots than a packing with no tables takes (src/PlanFewSlots.h).
constexpr std::uint32_t kLarge = 600;
constexpr std::uint32_t kSmall = 60;
constexpr std::uint32_t kMostRecords = 3;

struct OpRow {
    TraceRing::Entry entry{};
    ::fixy::FixedArray<TensorMeta, kMostRecords> records{};

    [[nodiscard]] std::uint32_t record_count() const noexcept {
        return std::uint32_t{entry.num_inputs} + std::uint32_t{entry.num_outputs};
    }
};

// The output of an op of the program.
[[nodiscard]] TensorMeta output_of(std::uint32_t op) noexcept {
    TensorMeta meta{};
    ::fixy::FixedArray<crucible::TensorDim, 2> const dims{crucible::tensor_dim(4),
                                                          crucible::tensor_dim(64 * (1 + std::int64_t{op * 7 % 13}))};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a shape of rank 2"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.storage_generation = crucible::StorageGeneration::known(crucible::AllocationCount{op + 1});
    meta.data_ptr = crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{(std::uint64_t{op} + 1) << 20});
    return meta;
}

[[nodiscard]] OpRow row_of(std::uint32_t op) noexcept {
    OpRow row{};
    row.entry.schema_hash = crucible::SchemaHash{0x6000 + op};
    row.entry.shape_hash = crucible::ShapeHash{0x7000 + op};
    row.entry.num_outputs = 1;
    if (op == 0) {
        row.records.set(::fixy::index<0>(), output_of(0));
        return row;
    }
    row.records.set(::fixy::index<0>(), output_of(op - 1));
    if (op % 5 != 0) {
        row.entry.num_inputs = 1;
        row.records.set(::fixy::index<1>(), output_of(op));
        return row;
    }
    row.entry.num_inputs = 2;
    row.records.set(::fixy::index<1>(), output_of(op / 2));
    row.records.set(::fixy::index<2>(), output_of(op));
    return row;
}

// What a region keeps of its program: its name, the size of its pool and a mix of the offsets of its slots.
struct Region final {
    crucible::ContentHash content_hash{};
    std::uint64_t pool_bytes = 0;
    std::uint64_t offsets = 0;
    bool has_plan = false;

    [[nodiscard]] bool operator==(Region const&) const noexcept = default;
};

[[nodiscard]] std::uint64_t mix_offsets(::fixy::View<crucible::TensorSlot const> slots) noexcept {
    std::uint64_t mixed = slots.size();
    for (crucible::TensorSlot const& slot : slots)
        mixed = (mixed ^ slot.offset_bytes) * 0x9E3779B97F4A7C15ULL;
    return mixed;
}

// The rows of one iteration in the log of a rig and in columns, as the build stage gathers them.
[[nodiscard]] crucible::TraceOpColumns append_iteration(crucible::test::RigLog& log, std::uint32_t ops) {
    ::fixy::HeapArray<MetaIndex> const starts = ::fixy::mint_heap_array_with<MetaIndex>(
        kAlloc, ::fixy::HeapCount<MetaIndex>::of_width(ops), [&log](std::size_t position) noexcept {
            OpRow const row = row_of(::fixy::narrow<std::uint32_t>(position).expect("a small count"));
            MetaIndex const start = log.append_metas(crucible::test::records_of(row.records, row.record_count()));
            CRUCIBLE_FATAL_INVARIANT(start.is_valid());
            return start;
        });
    return ::fixy::mint_heap_columns(
        kAlloc, ::fixy::ElementCount{ops},
        [](std::size_t position) noexcept {
            return row_of(::fixy::narrow<std::uint32_t>(position).expect("a small count")).entry;
        },
        [&starts = std::as_const(starts)](std::size_t position) noexcept {
            return *starts.get(position).expect("one start for each op");
        },
        [](std::size_t /*position*/) noexcept { return crucible::ScopeHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::CallsiteHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpDepth{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpTail{}; });
}

// One build of the iteration on the thread of the test, or none for a build that got no memory.  The scratch is a new
// one, so the build commits pages.  The host refuses count requests of the build from the one of the number first on, and
// the caller lifts the plant.
template <class Stopped>
[[nodiscard]] ::fixy::Option<BuiltRegion::Parts> try_build(Stopped& stopped, crucible::MetaLogConsumerView log,
                                                           crucible::TraceOpView ops, std::uint64_t first,
                                                           std::uint64_t count) {
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    return stopped.with_trace_build_state([ops, log, numerics, first,
                                           count](BackgroundThread::TraceBuildState& state) noexcept {
        crucible::TraceScratch scratch{Bytes{std::size_t{1} << 12}};
        ::fixy::Option<BuiltRegion::Parts> built{};
        scratch.arena.with_epoch<crucible::TraceGraphPlan>([ops, &state, log, numerics, first, count,
                                                            &built](crucible::TraceScratch::Epoch& epoch,
                                                                    crucible::TraceGraphSlot graph_slot) noexcept {
            plant(Asker::the_test, first, count);
            BackgroundThread::build_trace_from(state, log, kAlloc, kTest.cap().block, epoch, std::move(graph_slot), ops,
                                               {}, numerics)
                .match([&built](crucible::BuiltTrace trace) noexcept { built = ::fixy::some(std::move(trace.region)); },
                       [](BackgroundThread::BuildRefusal refused) noexcept {
                           CRUCIBLE_TEST_ASSERT(kTest, refused == BackgroundThread::BuildRefusal::NoMemory);
                       });
        });
        return built;
    });
}

// The same with no refusal.
template <class Stopped>
[[nodiscard]] BuiltRegion::Parts build_with_memory(Stopped& stopped, crucible::MetaLogConsumerView log,
                                                   crucible::TraceOpView ops) {
    BuiltRegion::Parts parts = try_build(stopped, log, ops, 0, 0).expect("the host has memory for the build");
    static_cast<void>(lift());
    return parts;
}

// Runs a body with a thread that runs no pipeline, and with the columns of one iteration.
template <class Body>
void with_iteration(std::uint32_t ops, Body const& body) {
    crucible::test::RigRing ring{};
    crucible::test::RigLog log{};
    crucible::TraceOpColumns const columns = append_iteration(log, ops);
    crucible::with_background_thread(
        kAlloc, ring.side(), log.side(), {},
        [&](BackgroundThread const&, auto stopped) noexcept { body(stopped, log.view(), columns); });
}

// The last step of a packing: the region with its plan, or the parts of a packing that got no memory.
[[nodiscard]] RegionPacker::Step pack(BuiltRegion::Parts parts) {
    RegionPacker::Step step = RegionPacker::start(kAlloc, std::move(parts));
    while (step.is<PlanPacking>()) {
        eff::cap::Nondet const nondet = kTest.cap().nondet;
        step = RegionPacker::step(std::move(step).expect<PlanPacking>("the loop tested it"), kAlloc, nondet,
                                  ::fixy::time::SpinDeadline::after(nondet, ::fixy::time::SpinBudget{100000}));
    }
    return step;
}

[[nodiscard]] Region region_of(PlannedRegion planned) {
    auto [parts, figures] = std::move(planned).open();
    BuiltRegion const region{std::move(parts)};
    return Region{.content_hash = region.content_hash(),
                  .pool_bytes =
                      figures.match([](crucible::PlanFigures const& plan_of) noexcept { return plan_of.pool_bytes; },
                                    [] noexcept { return std::uint64_t{0}; }),
                  .offsets = mix_offsets(region.slots()),
                  .has_plan = figures.is_some()};
}

// The region of the parts after a packing with no refusal.
[[nodiscard]] Region pack_with_memory(BuiltRegion::Parts parts) {
    return region_of(pack(std::move(parts)).expect<PlannedRegion>("the host has memory for the packing"));
}

// The region of the program with no refusal, built and packed on the thread of the test.
[[nodiscard]] Region expected_region(std::uint32_t ops) {
    ::fixy::Option<Region> expected{};
    with_iteration(ops, [&expected](auto& stopped, crucible::MetaLogConsumerView log, auto const& columns) noexcept {
        expected = ::fixy::some(pack_with_memory(build_with_memory(stopped, log, columns.view())));
    });
    Region const region = std::move(expected).expect("the body ran");
    CRUCIBLE_TEST_ASSERT(kTest, region.has_plan && region.pool_bytes != 0);
    return region;
}

// The thread of each round is new, so its first build gives the pointer map its first slots and doubles them.  A refusal
// of two requests in a row also covers a commit, because the scratch asks a second time for the run alone.
void test_each_refused_request_of_a_build() {
    Region const expected = expected_region(kLarge);
    for (std::uint64_t const count : ::fixy::FixedArray<std::uint64_t, 2>{1, 2}) {
        std::uint64_t refusals = 0;
        std::uint64_t const blocks_before = plan.refused_region_blocks.load_acquire();
        bool was_refused = true;
        for (std::uint64_t refused = 1; was_refused; ++refused) {
            with_iteration(kLarge, [&expected, refused, count, &refusals, &was_refused](
                                       auto& stopped, crucible::MetaLogConsumerView log, auto const& ops) noexcept {
                if (try_build(stopped, log, ops.view(), refused, count).is_none()) ++refusals;
                was_refused = lift() >= refused;
                // The state of the build goes on: the same ops give the region of a build with no refusal.
                CRUCIBLE_TEST_ASSERT(kTest, pack_with_memory(build_with_memory(stopped, log, ops.view())) == expected);
            });
        }
        // The Box of the arena, its block, and the two sizes of the map.  With two refusals, a commit too.
        std::uint64_t const blocks = plan.refused_region_blocks.load_acquire() - blocks_before;
        ::fixy::report(::fixy::Sink::Out,
                       "  {} refusals of a build for runs of {} requests, {} of the block of a region\n", refusals,
                       count, blocks);
        CRUCIBLE_TEST_ASSERT(kTest, refusals >= (count == 1 ? 4 : 5) && blocks >= 1);
    }
    ::fixy::check::pass(kTest, "  test_each_refused_request_of_a_build: PASSED\n");
}

void test_each_refused_request_of_a_packing() {
    Region const expected = expected_region(kLarge);
    std::uint64_t refusals = 0;
    with_iteration(
        kLarge, [&expected, &refusals](auto& stopped, crucible::MetaLogConsumerView log, auto const& ops) noexcept {
            bool was_refused = true;
            for (std::uint64_t refused = 1; was_refused; ++refused) {
                BuiltRegion::Parts parts = build_with_memory(stopped, log, ops.view());
                plant(Asker::the_test, refused, 1);
                RegionPacker::Step packed = pack(std::move(parts));
                was_refused = lift() >= refused;
                CRUCIBLE_TEST_ASSERT(kTest, packed.is<BuiltRegion::Parts>() == was_refused);
                if (was_refused) ++refusals;
                Region const region = std::move(packed).match(
                    [](PlanPacking) noexcept -> Region { ::fixy::fatal("the loop of pack ends with the packing"); },
                    [](PlannedRegion planned) noexcept { return region_of(std::move(planned)); },
                    [](BuiltRegion::Parts given_back) noexcept { return pack_with_memory(std::move(given_back)); });
                CRUCIBLE_TEST_ASSERT(kTest, region == expected);
            }
        });
    // The ids, a sort, the two rows of the tops, the cells, the three arrays of a round, the pieces of its lists and the
    // sort of the proof.
    ::fixy::report(::fixy::Sink::Out, "  {} refusals of a packing\n", refusals);
    CRUCIBLE_TEST_ASSERT(kTest, refusals >= 9);
    ::fixy::check::pass(kTest, "  test_each_refused_request_of_a_packing: PASSED\n");
}

// The gather has a column for each fact of an op and one for the tails.
void test_a_refused_gather_ends_the_ops() {
    constexpr std::uint64_t kOps = 700;
    constexpr std::uint64_t kColumns = 7;
    for (std::uint64_t refused = 1; refused <= kColumns + 1; ++refused) {
        crucible::PendingOps ops{};
        crucible::ScalarTail tail{};
        CRUCIBLE_FATAL_INVARIANT(tail.try_append(33, 5, crucible::ScalarType2::INT));
        for (std::uint64_t op = 0; op < kOps; ++op)
            ops.push_tailed(kAlloc, {}, crucible::HeldRecords{}, {}, {}, {}, tail);
        plant(Asker::the_test, refused, 1);
        auto const gathered = ops.try_gather(kAlloc);
        CRUCIBLE_TEST_ASSERT(kTest, lift() == ::fixy::min(refused, kColumns));
        CRUCIBLE_TEST_ASSERT(kTest, gathered.is_err() == (refused <= kColumns));
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_a_refused_gather_ends_the_ops: PASSED\n");
}

// What the publish stage gave.  That stage is the one writer, and the test reads it after a flush.
class Watch final {
public:
    Watch() noexcept = default;
    Watch(Watch const&) = delete("the callback of one thread names one watch");
    Watch& operator=(Watch const&) = delete("the callback of one thread names one watch");

    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        crucible::DagRef<crucible::RegionNode const> const region = ready.region;
        last = ::fixy::some(region->plan.option().match(
            [region](crucible::DagRef<crucible::MemoryPlan const> made) noexcept {
                return Region{.content_hash = region->content_hash,
                              .pool_bytes = made->pool_bytes,
                              .offsets = mix_offsets(made->slots.view()),
                              .has_plan = true};
            },
            [region] noexcept { return Region{.content_hash = region->content_hash}; }));
        ++publications;
    }

    std::uint64_t publications = 0;
    ::fixy::Option<Region> last{};
};

// Records the ops of an iteration from the op first to the one before end, and waits for room in the ring.
void record_ops(TraceRig& rig, std::uint32_t first, std::uint32_t end) {
    for (std::uint32_t op = first; op < end; ++op) {
        OpRow const row = row_of(op);
        while (!rig.has_room())
            pause_a_moment();
        CRUCIBLE_FATAL_INVARIANT(crucible::test::with_synthetic_op(
            row.entry, row.records, row.record_count(),
            [&rig](crucible::ValidatedOp const& valid) noexcept { return rig.record(valid); }));
    }
}

// What a pipeline did while its stage got refusals, and after them.
struct Outcome {
    std::uint64_t requests = 0;
    std::uint64_t refused_works = 0;
    std::uint64_t refused_packings = 0;
};

// How a case records the iterations of its refusals: one after the other, or each one behind the cut of the one before, while
// the planted stage waits in its first request.  Then the works and the markers of some batches wait for the stage.
enum class Pace : std::uint8_t {
    free,
    behind_a_held_stage,
};

// Records some iterations while the host refuses requests of one stage, and then some with no refusal.  The head of the next
// iteration closes the last one, so each flush comes behind the regions of its iterations.
[[nodiscard]] Outcome run_pipeline(Region const& expected, std::uint32_t ops, std::uint32_t refused_iterations,
                                   Asker asker, std::uint64_t first, std::uint64_t count, Pace pace = Pace::free) {
    constexpr std::uint32_t kHead = crucible::IterationDetector::K;
    constexpr std::uint32_t kLater = 3;
    Outcome outcome{};
    Watch watch{};
    TraceRig rig{};
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Watch::on_region_ready>(watch);
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            plan.holds_the_first.store_release(pace == Pace::behind_a_held_stage);
            plant(asker, first, count);
            for (std::uint32_t iteration = 0; iteration < refused_iterations; ++iteration) {
                record_ops(rig, 0, ops);
                // The head of this iteration gives the cut of the one before.  The first iteration has no cut, because a
                // period needs two.
                while (pace == Pace::behind_a_held_stage && bt.iterations_completed.get() + 1 < iteration)
                    pause_a_moment();
            }
            plan.holds_the_first.store_release(false);
            record_ops(rig, 0, kHead);
            // No flush waits for a marker that a refusal lost.
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            outcome.requests = lift();
            std::uint64_t const before = watch.publications;
            record_ops(rig, kHead, ops);
            for (std::uint32_t iteration = 1; iteration < kLater; ++iteration)
                record_ops(rig, 0, ops);
            record_ops(rig, 0, kHead);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            // With memory again, each iteration gives the region of a run with no refusal.
            CRUCIBLE_TEST_ASSERT(kTest, watch.publications == before + kLater);
            outcome.refused_works = bt.works_refused(BackgroundThread::BuildRefusal::NoMemory);
            outcome.refused_packings = bt.packings_refused();
            static_cast<void>(std::move(running).stop());
        });
    CRUCIBLE_TEST_ASSERT(kTest,
                         watch.last.is_some_and([&expected](Region const& last) noexcept { return last == expected; }));
    return outcome;
}

// One refused request at each place of the two stages.
void test_one_refusal_costs_one_region_at_most() {
    Region const expected = expected_region(kLarge);
    for (Asker const asker : ::fixy::FixedArray<Asker, 2>{Asker::the_build_stage, Asker::the_publish_stage}) {
        std::uint64_t refused_works = 0;
        std::uint64_t refused_packings = 0;
        std::uint64_t runs = 0;
        std::uint64_t const blocks_before = plan.refused_region_blocks.load_acquire();
        bool was_refused = true;
        for (std::uint64_t refused = 1; was_refused; ++refused) {
            Outcome const outcome = run_pipeline(expected, kLarge, 3, asker, refused, 1);
            was_refused = outcome.requests >= refused;
            CRUCIBLE_TEST_ASSERT(kTest, outcome.refused_works + outcome.refused_packings <= 1);
            refused_works += outcome.refused_works;
            refused_packings += outcome.refused_packings;
            ++runs;
        }
        std::uint64_t const blocks = plan.refused_region_blocks.load_acquire() - blocks_before;
        ::fixy::report(::fixy::Sink::Out,
                       "  {} runs, {} refused works, {} of them for the block of a region, and {} refused packings\n",
                       runs, refused_works, blocks, refused_packings);
        // The six columns of the ops, the Box of the arena, its block and the map.
        if (asker == Asker::the_build_stage)
            CRUCIBLE_TEST_ASSERT(kTest, refused_works >= 9 && blocks >= 1 && refused_packings == 0);
        if (asker == Asker::the_publish_stage) CRUCIBLE_TEST_ASSERT(kTest, refused_works == 0 && refused_packings >= 9);
    }
    ::fixy::check::pass(kTest, "  test_one_refusal_costs_one_region_at_most: PASSED\n");
}

// The detect stage keeps its marker while the build stage has some messages left, and the next work carries it.  The marker
// then needs a block of its own, and it takes the block of the work when the host refuses that one.  So each of these runs
// loses one region at most and no count.
void test_a_refused_marker_keeps_its_count() {
    constexpr std::uint32_t kIterations = 14;
    // The requests of the one build of a run.
    constexpr std::uint64_t kOfTheBuild = 10;
    Region const expected = expected_region(kLarge);
    std::uint64_t refused_markers = 0;
    bool was_refused = true;
    for (std::uint64_t refused = kOfTheBuild + 1; was_refused; ++refused) {
        Outcome const outcome =
            run_pipeline(expected, kLarge, kIterations, Asker::the_build_stage, refused, 1, Pace::behind_a_held_stage);
        was_refused = outcome.requests >= refused;
        CRUCIBLE_TEST_ASSERT(kTest, outcome.refused_works == (was_refused ? 1 : 0));
        if (was_refused) ++refused_markers;
    }
    ::fixy::report(::fixy::Sink::Out, "  {} refused markers\n", refused_markers);
    CRUCIBLE_TEST_ASSERT(kTest, refused_markers >= 3);
    ::fixy::check::pass(kTest, "  test_a_refused_marker_keeps_its_count: PASSED\n");
}

// Each request of the stage is refused for some hundred iterations.
void test_a_long_refusal_ends_with_the_region() {
    constexpr std::uint32_t kIterations = 1500;
    Region const expected = expected_region(kSmall);
    Outcome const build = run_pipeline(expected, kSmall, kIterations, Asker::the_build_stage, 1, UINT64_MAX);
    CRUCIBLE_TEST_ASSERT(kTest, build.refused_works == kIterations - 1 && build.refused_packings == 0);
    Outcome const publish = run_pipeline(expected, kSmall, kIterations, Asker::the_publish_stage, 1, UINT64_MAX);
    CRUCIBLE_TEST_ASSERT(kTest, publish.refused_packings == kIterations - 1 && publish.refused_works == 0);
    ::fixy::check::pass(kTest, "  test_a_long_refusal_ends_with_the_region: PASSED\n");
}

// A stage with no purger asks for it one time in a decay time, and not at each message.  Each flush is a message, so a stage
// that asks at each one makes more requests than flushes.  A slow host stays far from the bound, because each request more
// takes a whole decay time.
void test_a_refused_purger_rests_between_its_requests() {
    constexpr std::uint32_t kFlushes = 200;
    TraceRig rig{};
    plant(Asker::the_purger, 1, UINT64_MAX);
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            for (std::uint32_t flush = 0; flush < kFlushes; ++flush) {
                record_ops(rig, flush % kSmall, flush % kSmall + 1);
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            }
            std::uint64_t const requests = plan.requests.load_acquire();
            ::fixy::report(::fixy::Sink::Out, "  {} flushes, {} refused requests of the purger\n", kFlushes, requests);
            CRUCIBLE_TEST_ASSERT(kTest, requests >= 1 && requests < kFlushes / 2);
            // A refused purger costs no region.
            CRUCIBLE_TEST_ASSERT(kTest, bt.iterations_completed.get() != 0 && bt.packings_refused() == 0
                                            && bt.works_refused(BackgroundThread::BuildRefusal::NoMemory) == 0);
            // The park of the idle stage ends at its next request, and the host then gives the block.
            plant(Asker::the_purger, 1, 0);
            while (plan.requests.load_acquire() == 0)
                pause_a_moment();
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            static_cast<void>(std::move(running).stop());
        });
    static_cast<void>(lift());
    ::fixy::check::pass(kTest, "  test_a_refused_purger_rests_between_its_requests: PASSED\n");
}

}  // namespace

int main() {
    test_a_refused_gather_ends_the_ops();
    test_each_refused_request_of_a_build();
    test_each_refused_request_of_a_packing();
    test_one_refusal_costs_one_region_at_most();
    test_a_refused_marker_keeps_its_count();
    test_a_long_refusal_ends_with_the_region();
    test_a_refused_purger_rests_between_its_requests();
    ::fixy::check::pass(kTest, "test_stage_refused_memory: all tests passed\n");
    return 0;
}

#pragma once

// A host that refuses memory to one stage of the pipeline, for the tests of the refusals.
//
//   plant(asker, first, count)    the host refuses count requests of one thread from the one of the number first on
//   lift()                        ends the refusals, and gives the count of the requests since the plant
//   record_ops(rig, first, end)   records ops of the program of the cases
//   Watch                         the regions that the publish stage gave
//
// A program links with a wrapper of each door through which the stages ask for memory: the two takes of the heap that can
// refuse, the plain one and the one with huge pages, their second request, and the commit of reserved pages (--wrap of the
// linker in test/CMakeLists.txt).  This header defines the wrappers, so each program includes it in one unit.

#include "test_harness.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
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

namespace crucible::test {

inline constexpr ::fixy::TestRunnerCtx kRefusalTest{::foundation::effects::testing::test()};

// The thread whose requests a case counts.  The publish stage makes its purger of the host at its first park.  That time is
// no fixed place between its other requests, so the purger counts for itself.
enum class Asker : std::uint8_t {
    nobody,
    the_test,
    the_drain_stage,
    the_detect_stage,
    the_build_stage,
    the_publish_stage,
    the_purger,
};

// The requests of the planted thread since the plant, and the run of them that the host refuses.  The requests start at 1.
// The test writes the plan while the stages have no work, and the planted thread counts.
struct RefusalPlan final {
    ::foundation::core::Atomic<Asker> asker{Asker::nobody};
    ::foundation::core::Atomic<std::uint64_t> first_refused{0};
    ::foundation::core::Atomic<std::uint64_t> count{0};
    // The host gives each request of at most so many bytes, also in the run.
    ::foundation::core::Atomic<std::uint64_t> given_bytes{0};
    ::foundation::core::Atomic<std::uint64_t> requests{0};
    // The requests that the host refused since the plant.
    ::foundation::core::Atomic<std::uint64_t> refusals{0};
    // The refused blocks of a region since the start of the program.  Only the build asks at the door with huge pages.
    ::foundation::core::Atomic<std::uint64_t> refused_region_blocks{0};
    // True while the planted thread waits in its first request.
    ::foundation::core::Atomic<bool> holds_the_first{false};
};
inline constinit RefusalPlan plan{};

inline void plant(Asker asker, std::uint64_t first, std::uint64_t count, std::uint64_t given_bytes = 0) noexcept {
    plan.requests.store_release(0);
    plan.refusals.store_release(0);
    plan.given_bytes.store_release(given_bytes);
    plan.first_refused.store_release(first);
    plan.count.store_release(count);
    plan.asker.store_release(asker);
}

inline void pause_a_moment() noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<100000>(kRefusalTest).sleep_for(100000));
}

// Ends the refusals, and gives the count of the requests since the plant.
inline std::uint64_t lift() noexcept {
    plan.asker.store_release(Asker::nobody);
    return plan.requests.load_acquire();
}

// True when the text of a file comm starts with the name.
[[nodiscard]] inline bool has_name(::fixy::TextView comm, ::fixy::thread::ThreadName const& name) noexcept {
    ::fixy::FixedText<::fixy::thread::ThreadName::capacity> wanted{};
    for (char const character : name.text) {
        if (character == '\0') break;
        CRUCIBLE_FATAL_INVARIANT(wanted.append(character).is_ok());
    }
    return ::fixy::starts_with(comm, wanted.view());
}

// The stage of the calling thread, by the name that the pipeline gave it.
[[nodiscard]] inline Asker find_asker() noexcept {
    ::fixy::FixedText<32> comm{};
    if (::foundation::os::read_file(kRefusalTest.cap().io, kRefusalTest.cap().block, "/proc/thread-self/comm", comm)
            .is_err())
        return Asker::the_test;
    if (has_name(comm.view(), BackgroundThread::drain_thread_name)) return Asker::the_drain_stage;
    if (has_name(comm.view(), BackgroundThread::detect_thread_name)) return Asker::the_detect_stage;
    if (has_name(comm.view(), BackgroundThread::build_thread_name)) return Asker::the_build_stage;
    if (has_name(comm.view(), BackgroundThread::publish_thread_name)) return Asker::the_publish_stage;
    return Asker::the_test;
}

// The stage of this thread after its first request under a plant, and the answer of its last first request.
inline constinit thread_local Asker this_asker = Asker::nobody;
inline constinit thread_local bool refuses_the_second_request = false;

[[nodiscard]] inline bool refuses_this_request(std::uint64_t bytes) noexcept {
    Asker const asker = plan.asker.load_acquire();
    if (asker == Asker::nobody) return false;
    if (this_asker == Asker::nobody) this_asker = find_asker();
    bool const is_purger = this_asker == Asker::the_publish_stage && bytes == sizeof(::fixy::pages::HostChunkPurger);
    if ((is_purger ? Asker::the_purger : this_asker) != asker) return false;
    std::uint64_t const request = plan.requests.fetch_add_acq_rel(1) + 1;
    while (request == 1 && plan.holds_the_first.load_acquire())
        pause_a_moment();
    bool const is_refused = request - plan.first_refused.load_acquire() < plan.count.load_acquire()
                         && bytes > plan.given_bytes.load_acquire();
    if (is_refused) static_cast<void>(plan.refusals.fetch_add_acq_rel(1));
    return is_refused;
}

// The first request of a take.  The answer holds for its second request too.
[[nodiscard]] inline bool refuses_this_take(std::uint64_t bytes) noexcept {
    refuses_the_second_request = refuses_this_request(bytes);
    return refuses_the_second_request;
}

// The same for the block of a region.
[[nodiscard]] inline bool refuses_this_region_block(std::uint64_t bytes) noexcept {
    bool const is_refused = refuses_this_take(bytes);
    if (is_refused) static_cast<void>(plan.refused_region_blocks.fetch_add_acq_rel(1));
    return is_refused;
}

// The answer of a wrapper: the refusal, or what the door gives.
template <class Refusal, class Ask>
[[nodiscard]] auto answer_request(bool is_refused, Refusal refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused) return refusal;
    return ask();
}

}  // namespace crucible::test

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
    return ::crucible::test::answer_request(
        ::crucible::test::refuses_this_take(bytes), nullptr, [bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
}
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept {
    return ::crucible::test::answer_request(
        ::crucible::test::refuses_this_region_block(bytes), nullptr, [bytes, alignment, written_now, block] noexcept {
            return __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
                bytes, alignment, written_now, block);
        });
}
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return ::crucible::test::answer_request(
        ::crucible::test::refuses_the_second_request, ::fixy::err(::foundation::alloc::AllocError::out_of_memory),
        [bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
}
Committed __wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept {
    return ::crucible::test::answer_request(
        ::crucible::test::refuses_this_request(1), ::fixy::err(::foundation::os::Errno::enomem),
        [&self, &range] noexcept {
            return __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(self, range);
        });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace crucible::test {

// The program of each case: a chain of ops.  Op i reads the output of op i - 1, and each fifth op also the output of op
// i / 2, so some slots live long.  Each output has a storage of its own.
//
// The large program has more storages than half of the first slots of the pointer map, so its build grows the map.  The
// small one has more internal slots than a packing with no tables takes (src/PlanFewSlots.h).
inline constexpr std::uint32_t kLarge = 600;
inline constexpr std::uint32_t kSmall = 60;
inline constexpr std::uint32_t kMostRecords = 3;

struct OpRow {
    TraceRing::Entry entry{};
    ::fixy::FixedArray<TensorMeta, kMostRecords> records{};

    [[nodiscard]] std::uint32_t record_count() const noexcept {
        return std::uint32_t{entry.num_inputs} + std::uint32_t{entry.num_outputs};
    }
};

// The output of an op of the program.
[[nodiscard]] inline TensorMeta output_of(std::uint32_t op) noexcept {
    TensorMeta meta{};
    ::fixy::FixedArray<TensorDim, 2> const dims{tensor_dim(4), tensor_dim(64 * (1 + std::int64_t{op * 7 % 13}))};
    meta.set_shape(contiguous_tensor_shape(TensorSizes{dims.view()}).expect("a shape of rank 2"));
    meta.dtype = ScalarType::Float;
    meta.device_type = DeviceType::CPU;
    meta.storage_generation = StorageGeneration::known(AllocationCount{op + 1});
    meta.data_ptr = mint_synthetic_data_ptr(SyntheticAddress{(std::uint64_t{op} + 1) << 20});
    return meta;
}

[[nodiscard]] inline OpRow row_of(std::uint32_t op) noexcept {
    OpRow row{};
    row.entry.schema_hash = SchemaHash{0x6000 + op};
    row.entry.shape_hash = ShapeHash{0x7000 + op};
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
    ContentHash content_hash{};
    std::uint64_t pool_bytes = 0;
    std::uint64_t offsets = 0;
    bool has_plan = false;

    [[nodiscard]] bool operator==(Region const&) const noexcept = default;
};

[[nodiscard]] inline std::uint64_t mix_offsets(::fixy::View<TensorSlot const> slots) noexcept {
    std::uint64_t mixed = slots.size();
    for (TensorSlot const& slot : slots)
        mixed = (mixed ^ slot.offset_bytes) * 0x9E3779B97F4A7C15ULL;
    return mixed;
}

// What the publish stage gave.  That stage is the one writer, and the test reads it after a flush.
class Watch final {
public:
    Watch() noexcept = default;
    Watch(Watch const&) = delete("the callback of one thread names one watch");
    Watch& operator=(Watch const&) = delete("the callback of one thread names one watch");

    void on_region_ready(MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        DagRef<RegionNode const> const region = ready.region;
        Region const given = region->plan.option().match(
            [region](DagRef<MemoryPlan const> made) noexcept {
                return Region{.content_hash = region->content_hash,
                              .pool_bytes = made->pool_bytes,
                              .offsets = mix_offsets(made->slots.view()),
                              .has_plan = true};
            },
            [region] noexcept { return Region{.content_hash = region->content_hash}; });
        if (last.is_some_and([&given](Region const& before) noexcept { return before != given; })) ++changes;
        last = ::fixy::some(given);
        ++publications;
    }

    std::uint64_t publications = 0;
    // The regions that differ from the one before.  With none of them, the last region stands for each one.
    std::uint64_t changes = 0;
    ::fixy::Option<Region> last{};
};

// Records the ops of an iteration from the op first to the one before end, and waits for room in the ring.
inline void record_ops(TraceRig& rig, std::uint32_t first, std::uint32_t end) {
    for (std::uint32_t op = first; op < end; ++op) {
        OpRow const row = row_of(op);
        while (!rig.has_room())
            pause_a_moment();
        CRUCIBLE_FATAL_INVARIANT(
            with_synthetic_op(row.entry, row.records, row.record_count(),
                              [&rig](ValidatedOp const& valid) noexcept { return rig.record(valid); }));
    }
}

// How a case records the iterations of its refusals: one after the other, or each one behind the cut of the one before, while
// the planted stage waits in its first request.  Then the works and the markers of some batches wait for the stage.
enum class Pace : std::uint8_t {
    free,
    behind_a_held_stage,
};

}  // namespace crucible::test

// The packing of the slots of a recorded trace beside its plain form (test/plain_plan.h).
//
// The trace holds 1091 ops and 2369 metadata records of a small language model on a CPU, in
// the first format.  The load of a trace drops the addresses of its records, because they have
// a meaning only in the process of the writer.  Here an address only names a tensor, so the
// test reads the records from the file itself.
//
// An output begins a slot, but for an output at the address of an input of its op, which the
// op writes in place.  Each later input at that address keeps the slot alive, until an output
// begins a slot there again.  An input at an address that no output gave is an external slot,
// as a parameter is.  So the lives and the sizes are the ones of a real program.
//
// The second set repeats the trace, each time behind the ops of the time before.  So the
// slots of one time meet none of another, and the set passes one round of the packing.

#include "plain_plan.h"

#include <crucible/TraceLoader.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using crucible::FirstTraceMetaRecord;
using crucible::OpIndex;
using crucible::SlotId;
using crucible::TensorSlot;
using ::foundation::effects::Alloc;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The counts of the trace, which the test of the loader states too.
constexpr uint32_t kTraceOps = 1091;
constexpr uint32_t kTraceMetas = 2369;

constexpr std::size_t kFirstOpAt = crucible::TRACE_HEADER_BYTES;
constexpr std::size_t kFirstMetaAt = kFirstOpAt + kTraceOps * crucible::TRACE_FIRST_OP_BYTES;

// The bytes of the trace file up to its last metadata record.
[[nodiscard]] ::fixy::HeapArray<std::byte> read_records() {
    ::fixy::fs::RootPlan plan{};
    static_cast<void>(plan.add<::fixy::fs::read_root_rights>(::fixy::absolute_path(CRUCIBLE_TEST_DATA_DIRECTORY))
                          .expect("the plan holds the directory of the recorded trace"));
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(kTest, plan);
    const ::fixy::AbsolutePath path =
        ::fixy::sanitize_absolute_path(
            ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{CRUCIBLE_TEST_FIRST_FORMAT_TRACE}))
            .expect("the path of the trace has no parent component");
    const crucible::detail::TraceFile file =
        crucible::detail::open_trace_file_(kTest, ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots.ref(), path)
                                                      .expect("the trace is beneath its directory"))
            .expect("the trace file opens");
    constexpr std::size_t kBytes = kFirstMetaAt + kTraceMetas * crucible::TRACE_FIRST_META_BYTES;
    auto bytes = ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<std::byte>::constant<kBytes>(), std::byte{0});
    return ::fixy::with_mut(std::move(bytes), [&file](auto run) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::detail::read_exact_(kTest, file.ref(), std::move(run)).is_ok());
    });
}

// A slot of the trace, with the address that names it.
struct TracedSlot {
    uint64_t address = 0;
    uint64_t nbytes = 0;
    uint32_t birth = 0;
    uint32_t death = 0;
    bool is_external = false;
};

// The slots of the trace while the test reads its records.  Complexity: O(slots) for each
// record.
class TracedSlots {
public:
    // A record of an input of the op.
    void read_input(FirstTraceMetaRecord const& meta, uint32_t op) noexcept {
        if (meta.address == 0) return;
        if (!keep_alive_(meta, op, 0)) begin_(meta, op, true);
    }

    // A record of an output of the op.
    void read_output(FirstTraceMetaRecord const& meta, uint32_t op) noexcept {
        if (meta.address == 0) return;
        // An input of the op put its death at the op, and then the op writes in place.
        if (!keep_alive_(meta, op, op)) begin_(meta, op, false);
    }

    [[nodiscard]] uint32_t count() const noexcept { return count_; }

    // The slots of `times` runs of the trace, one behind the other.
    [[nodiscard]] ::fixy::HeapArray<TensorSlot> repeat(uint32_t times) const noexcept {
        const auto put_all = [this, times](auto& lease) noexcept {
            for (uint32_t time = 0; time < times; ++time) {
                uint32_t position = 0;
                for (TracedSlot const& traced : slots_.view().window(0, count_).expect("the slots of the trace")) {
                    TensorSlot slot{};
                    slot.nbytes = traced.nbytes;
                    slot.birth_op = OpIndex{time * kTraceOps + traced.birth};
                    slot.death_op = OpIndex{time * kTraceOps + traced.death};
                    slot.is_external = traced.is_external;
                    slot.slot_id = SlotId{time * count_ + position};
                    lease.put(slot);
                    ++position;
                }
            }
        };
        return ::fixy::mint_heap_array_written<TensorSlot>(
            kAlloc, ::fixy::HeapCount<TensorSlot>::of_width(times * count_), put_all);
    }

private:
    // Moves the death of the last slot at the address to the op, when that slot lives at the
    // op `since` or after it.
    [[nodiscard]] bool keep_alive_(FirstTraceMetaRecord const& meta, uint32_t op, uint32_t since) noexcept {
        for (uint32_t position = count_; position != 0; --position) {
            const auto slot = slots_.get(position - 1).expect("a slot of the trace");
            if (slot->address != meta.address) continue;
            if (slot->death < since) return false;
            slots_.update(position - 1, [&meta, op](TracedSlot& kept) noexcept {
                kept.death = op;
                kept.nbytes = ::fixy::max(kept.nbytes, uint64_t{meta.storage_nbytes});
            });
            return true;
        }
        return false;
    }

    void begin_(FirstTraceMetaRecord const& meta, uint32_t op, bool is_external) noexcept {
        slots_.update(count_, [&meta, op, is_external](TracedSlot& slot) noexcept {
            slot = TracedSlot{.address = meta.address,
                              .nbytes = meta.storage_nbytes,
                              .birth = op,
                              .death = op,
                              .is_external = is_external};
        });
        ++count_;
    }

    ::fixy::HeapArray<TracedSlot> slots_ =
        ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<TracedSlot>::constant<kTraceMetas>(), TracedSlot{});
    uint32_t count_ = 0;
};

[[nodiscard]] TracedSlots read_slots(::fixy::View<std::byte const> bytes) noexcept {
    using crucible::TRACE_FIRST_META_BYTES;
    using crucible::TRACE_FIRST_OP_BYTES;
    using crucible::TraceOpRecord;
    TracedSlots slots{};
    std::size_t meta_at = kFirstMetaAt;
    for (uint32_t op = 0; op < kTraceOps; ++op) {
        const auto record =
            bytes.window<TRACE_FIRST_OP_BYTES>(kFirstOpAt + op * TRACE_FIRST_OP_BYTES).expect("the op is in the file");
        const auto inputs = crucible::detail::read_record_field_<uint16_t, offsetof(TraceOpRecord, num_inputs)>(record);
        const auto outputs =
            crucible::detail::read_record_field_<uint16_t, offsetof(TraceOpRecord, num_outputs)>(record);
        for (uint32_t position = 0; position < uint32_t{inputs} + outputs; ++position) {
            const FirstTraceMetaRecord meta =
                ::fixy::decode<FirstTraceMetaRecord>(
                    bytes.window<TRACE_FIRST_META_BYTES>(meta_at).expect("the metadata record is in the file"))
                    .expect("each byte string is a record");
            if (position < inputs) {
                slots.read_input(meta, op);
            } else {
                slots.read_output(meta, op);
            }
            meta_at += TRACE_FIRST_META_BYTES;
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, meta_at == bytes.size());
    return slots;
}

void test_recorded_slots() {
    const ::fixy::HeapArray<std::byte> records = read_records();
    const TracedSlots slots = read_slots(records.view());
    const ::fixy::HeapArray<TensorSlot> once = slots.repeat(1);
    uint32_t packed = 0;
    for (TensorSlot const& slot : once.view())
        packed += crucible::test::is_packed(slot) ? 1U : 0U;
    ::fixy::report(::fixy::Sink::Out, "  the trace holds {} slots, {} of them in the pool\n", slots.count(), packed);
    CRUCIBLE_TEST_ASSERT(kTest, packed > 200 && packed < slots.count());
    crucible::test::expect_the_plain_plan(kTest, kAlloc, once.view());

    // One round and some slots of a second one.
    const uint32_t times = crucible::test::kPlanRoundSlots / packed + 1;
    const ::fixy::HeapArray<TensorSlot> often = slots.repeat(times);
    crucible::test::expect_the_plain_plan(kTest, kAlloc, often.view());
    ::fixy::check::pass(kTest, "  test_recorded_slots: PASSED\n");
}

}  // namespace

int main() {
    test_recorded_slots();
    ::fixy::check::pass(kTest, "test_plan_recorded: all tests passed\n");
    return 0;
}

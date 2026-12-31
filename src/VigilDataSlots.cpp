// The body of the list of the data slots of a region of crucible/Vigil.h, which each activation and
// each switch of a region writes.
//
// This unit holds no other body.  The dispatch library of the vessel activates regions, and it takes
// each member of the archive that holds a symbol it needs.  The bodies of src/Vigil.cpp start the
// background pipeline, so a body beside them would bring a second copy of the pipeline into that
// library, with the functions of the C library that start a thread.

#include <crucible/Vigil.h>

#include <fixy/Core.h>

#include <cstdint>
#include <utility>

namespace crucible {

Vigil::ListedScalars Vigil::list_data_slots_(::foundation::effects::Alloc a, const RegionNode& region,
                                             uint32_t resume_op) {
    const auto each_slot = [&region](auto&& on_slot) {
        for (uint32_t i = 0; i < region.num_ops(); i++) {
            const TraceEntry& te = region.op_at(i);
            const DataSlots data = te.scalar_kinds.data_slots();
            if (data.has_data()) {
                uint32_t position = 0;
                for (const int64_t value : te.scalar_args()) {
                    for (const ScalarSlot slot : scalar_slot_at(position)) {
                        if (data.role(slot) == ScalarRole::DATA)
                            on_slot(BoundScalar{.op = OpIndex{i},
                                                .place = ScalarPlace{slot},
                                                .position = ::fixy::narrow<uint8_t>(position).expect(
                                                    "an inline slot is at a position below kScalarSlots"),
                                                .value = value});
                    }
                    ++position;
                }
            }
            uint32_t tail_position = 0;
            for (const ScalarTailSlot& tail_slot : te.scalar_tail()) {
                if (tail_slot.role == TailRole::DATA)
                    on_slot(BoundScalar{.op = OpIndex{i},
                                        .place = ScalarPlace{TailIndex::check(tail_position)
                                                                 .expect("a tail holds at most kScalarTailCapacity")},
                                        .position = tail_slot.position,
                                        .value = tail_slot.value});
                ++tail_position;
            }
        }
    };
    uint32_t count = 0;
    each_slot([&count](const BoundScalar&) noexcept { ++count; });
    ListedScalars listed{.slots =
                             ::fixy::mint_heap_array(a, ::fixy::HeapCount<BoundScalar>::of_width(count), BoundScalar{}),
                         .next = count};
    uint32_t filled = 0;
    listed.slots = ::fixy::with_mut(
        std::move(listed.slots), [&each_slot, &filled, &next = listed.next, count, resume_op](auto scalars) noexcept {
            each_slot([&](const BoundScalar& bound) noexcept {
                auto slot = scalars.get_mut(filled).expect("the first pass counted each slot");
                *slot = bound;
                if (next == count && bound.op.raw() >= resume_op) next = filled;
                ++filled;
            });
        });
    return listed;
}

}  // namespace crucible
